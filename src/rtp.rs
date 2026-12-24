use bytes::{Buf, BufMut, Bytes, BytesMut};
use crate::error::{Aes67Error, Result};
use std::time::Instant;

/// RTP Version (RFC 3550)
pub const RTP_VERSION: u8 = 2;

/// AES67 RTP payload type for L24/48000/2 (24-bit 48kHz stereo)
pub const RTP_PAYLOAD_TYPE_L24_48K_STEREO: u8 = 98; // Dynamic range 96-127

/// RTP header size in bytes (without CSRC)
pub const RTP_HEADER_SIZE: usize = 12;

/// Maximum RTP packet size (MTU - IP/UDP headers)
pub const MAX_RTP_PACKET_SIZE: usize = 1472;

/// RTP Header (RFC 3550)
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(C, packed)]
pub struct RtpHeader {
    /// Version (2 bits) | Padding (1 bit) | Extension (1 bit) | CSRC count (4 bits)
    pub v_px_cc: u8,
    /// Marker (1 bit) | Payload Type (7 bits)
    pub m_pt: u8,
    /// Sequence number (16 bits)
    pub sequence: u16,
    /// Timestamp (32 bits)
    pub timestamp: u32,
    /// Synchronization Source (SSRC) (32 bits)
    pub ssrc: u32,
}

impl RtpHeader {
    pub fn new(payload_type: u8, sequence: u16, timestamp: u32, ssrc: u32) -> Self {
        Self {
            v_px_cc: (RTP_VERSION << 6) | 0x00, // V=2, P=0, X=0, CC=0
            m_pt: payload_type & 0x7F,           // M=0, PT=payload_type
            sequence,
            timestamp,
            ssrc,
        }
    }

    pub fn with_marker(mut self, marker: bool) -> Self {
        if marker {
            self.m_pt |= 0x80;
        }
        self
    }

    pub fn version(&self) -> u8 {
        self.v_px_cc >> 6
    }

    pub fn padding(&self) -> bool {
        (self.v_px_cc & 0x20) != 0
    }

    pub fn extension(&self) -> bool {
        (self.v_px_cc & 0x10) != 0
    }

    pub fn csrc_count(&self) -> u8 {
        self.v_px_cc & 0x0F
    }

    pub fn marker(&self) -> bool {
        (self.m_pt & 0x80) != 0
    }

    pub fn payload_type(&self) -> u8 {
        self.m_pt & 0x7F
    }

    pub fn encode(&self, buf: &mut BytesMut) {
        buf.put_u8(self.v_px_cc);
        buf.put_u8(self.m_pt);
        buf.put_u16(self.sequence);
        buf.put_u32(self.timestamp);
        buf.put_u32(self.ssrc);
    }

    pub fn decode(buf: &mut Bytes) -> Result<Self> {
        if buf.remaining() < RTP_HEADER_SIZE {
            return Err(Aes67Error::RtpParse("Buffer too small for RTP header".into()));
        }
        let v_px_cc = buf.get_u8();
        let m_pt = buf.get_u8();
        let sequence = buf.get_u16();
        let timestamp = buf.get_u32();
        let ssrc = buf.get_u32();

        if (v_px_cc >> 6) != RTP_VERSION {
            return Err(Aes67Error::RtpParse(format!("Invalid RTP version: {}", v_px_cc >> 6)));
        }

        Ok(Self {
            v_px_cc,
            m_pt,
            sequence,
            timestamp,
            ssrc,
        })
    }
}

/// AES67-specific RTP packet with 24-bit audio payload
#[derive(Debug, Clone)]
pub struct Aes67RtpPacket {
    pub header: RtpHeader,
    pub payload: Bytes,
    pub receive_time: Option<std::time::Instant>,
}

impl Aes67RtpPacket {
    pub fn new(header: RtpHeader, payload: Bytes) -> Self {
        Self {
            header,
            payload,
            receive_time: None,
        }
    }

    pub fn with_receive_time(mut self, time: std::time::Instant) -> Self {
        self.receive_time = Some(time);
        self
    }

    /// Get payload as 24-bit samples (3 bytes per sample)
    pub fn samples_24bit(&self) -> impl Iterator<Item = i32> + '_ {
        self.payload.chunks_exact(3).map(|chunk| {
            let mut bytes = [0u8; 4];
            bytes[1..4].copy_from_slice(chunk);
            // Sign-extend from 24-bit to 32-bit: place the 24-bit value in the
            // high bytes of a u32, reinterpret as i32, then arithmetic-shift.
            let val = u32::from_be_bytes([0, chunk[0], chunk[1], chunk[2]]) as i32;
            (val << 8) >> 8
        })
    }

    /// Get number of frames in this packet (interleaved across `channels`)
    pub fn frame_count(&self, channels: usize) -> usize {
        if channels == 0 {
            return 0;
        }
        self.payload.len() / 3 / channels
    }

    /// Encode packet to bytes
    pub fn encode(&self) -> Bytes {
        let mut buf = BytesMut::with_capacity(RTP_HEADER_SIZE + self.payload.len());
        self.header.encode(&mut buf);
        buf.extend_from_slice(&self.payload);
        buf.freeze()
    }

    /// Decode packet from bytes
    pub fn decode(data: Bytes) -> Result<Self> {
        let mut buf = data;
        let header = RtpHeader::decode(&mut buf)?;
        let payload = buf;
        Ok(Self::new(header, payload))
    }
}

/// RTP Session state for sender/receiver
#[derive(Debug, Clone)]
pub struct RtpSession {
    pub ssrc: u32,
    pub sequence: u16,
    pub timestamp: u32,
    pub timestamp_increment: u32, // samples per packet
    pub last_rtcp_time: Option<std::time::Instant>,
    /// Session start instant; transit times are measured relative to this.
    pub session_start: Instant,
    pub packets_sent: u64,
    pub octets_sent: u64,
    pub packets_received: u64,
    pub octets_received: u64,
    pub max_sequence: u16,
    pub cycles: u32,
    pub base_seq: u16,
    pub bad_seq: u32,
    pub probation: u32,
    pub received_prior: u32,
    pub expected_prior: u32,
    pub jitter: f64,
    pub transit: i64,
}

impl RtpSession {
    pub fn new(ssrc: u32, samples_per_packet: u32) -> Self {
        use rand::Rng;
        let mut rng = rand::rng();
        Self {
            ssrc,
            sequence: rng.random(),
            timestamp: rng.random(),
            timestamp_increment: samples_per_packet,
            last_rtcp_time: None,
            session_start: Instant::now(),
            packets_sent: 0,
            octets_sent: 0,
            packets_received: 0,
            octets_received: 0,
            max_sequence: 0,
            cycles: 0,
            base_seq: 0,
            bad_seq: 0,
            probation: 2,
            received_prior: 0,
            expected_prior: 0,
            jitter: 0.0,
            transit: 0,
        }
    }

    pub fn next_packet_header(&mut self, marker: bool) -> RtpHeader {
        let header = RtpHeader::new(
            RTP_PAYLOAD_TYPE_L24_48K_STEREO,
            self.sequence,
            self.timestamp,
            self.ssrc,
        ).with_marker(marker);

        self.sequence = self.sequence.wrapping_add(1);
        self.timestamp = self.timestamp.wrapping_add(self.timestamp_increment);
        self.packets_sent += 1;

        header
    }

    pub fn update_reception_stats(&mut self, seq: u16, arrival_time: std::time::Instant, octets: u64) {
        // RFC 3550 Appendix A.1 - Sequence number validation
        if self.probation > 0 {
            if seq == self.max_sequence.wrapping_add(1) {
                self.probation -= 1;
                if self.probation == 0 {
                    self.init_seq(seq);
                }
            } else {
                self.probation = 2;
            }
        } else if self.is_valid_sequence(seq) {
            self.update_seq(seq);
        }

        // Jitter calculation (RFC 3550 Section 6.4.1). Transit is the absolute
        // arrival time so that the delta between consecutive packets reflects
        // real inter-arrival spacing.
        let transit = arrival_time
            .duration_since(self.session_start)
            .as_micros() as i64;
        let d = transit - self.transit;
        self.transit = transit;
        if d < 0 {
            d = -d;
        }
        self.jitter += (d as f64 - self.jitter) / 16.0;

        self.packets_received += 1;
        self.octets_received += octets;
        // received_prior and expected_prior are snapshotted by the RTCP module
        // when an SR/RR is processed (RFC 3550 Appendix A.8).
    }

    fn init_seq(&mut self, seq: u16) {
        self.base_seq = seq;
        self.max_sequence = seq;
        self.cycles = 0;
        self.bad_seq = 0;
        self.probation = 0;
    }

    fn is_valid_sequence(&self, seq: u16) -> bool {
        let udelta = seq.wrapping_sub(self.max_sequence) as u32;
        udelta < 100 // MAX_DROPOUT
    }

    fn update_seq(&mut self, seq: u16) {
        let udelta = seq.wrapping_sub(self.max_sequence) as u32;
        if udelta < 3000 { // MAX_MISORDER
            if seq == self.max_sequence.wrapping_add(1) {
                self.max_sequence = seq;
            } else if udelta > 0 {
                self.max_sequence = seq;
            }
        } else if udelta > (u16::MAX as u32 - 3000) {
            // Sequence wrapped: count the 16-bit extension cycle. The full
            // extended sequence number is (cycles << 16) | seq, computed where needed.
            self.cycles = self.cycles.wrapping_add(1);
            self.max_sequence = seq;
        }
    }
}

/// Create AES67 RTP packet from 24-bit PCM samples
pub fn create_rtp_packet_from_samples(
    session: &mut RtpSession,
    samples: &[i32], // interleaved L/R 24-bit in 32-bit container
    marker: bool,
) -> Aes67RtpPacket {
    let header = session.next_packet_header(marker);
    let mut payload = BytesMut::with_capacity(samples.len() * 3);

    for &sample in samples {
        // Clamp to 24-bit range
        let clamped = sample.clamp(-0x800000, 0x7FFFFF);
        let bytes = (clamped as u32).to_be_bytes();
        payload.extend_from_slice(&bytes[1..4]); // Skip first byte (24-bit)
    }

    Aes67RtpPacket::new(header, payload.freeze())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_rtp_header_encode_decode() {
        let header = RtpHeader::new(98, 1234, 0x12345678, 0xDEADBEEF);
        let mut buf = BytesMut::new();
        header.encode(&mut buf);
        let decoded = RtpHeader::decode(&mut buf.freeze()).unwrap();
        assert_eq!(header, decoded);
    }

    #[test]
    fn test_rtp_header_marker() {
        let header = RtpHeader::new(98, 0, 0, 0).with_marker(true);
        assert!(header.marker());
        assert_eq!(header.payload_type(), 98);
    }

    #[test]
    fn test_aes67_packet_roundtrip() {
        let mut session = RtpSession::new(0x12345678, 48);
        let samples: Vec<i32> = (0..96).map(|i| (i as i32) << 8).collect(); // 48 frames stereo
        let packet = create_rtp_packet_from_samples(&mut session, &samples, false);
        let encoded = packet.encode();
        let decoded = Aes67RtpPacket::decode(encoded).unwrap();

        assert_eq!(packet.header.sequence, decoded.header.sequence);
        assert_eq!(packet.header.timestamp, decoded.header.timestamp);
        assert_eq!(packet.header.ssrc, decoded.header.ssrc);
        assert_eq!(packet.payload, decoded.payload);
    }

    #[test]
    fn test_24bit_sample_conversion() {
        let sample: i32 = 0x7FFFFF; // Max positive 24-bit
        let bytes = (sample as u32).to_be_bytes();
        let mut payload = BytesMut::new();
        payload.extend_from_slice(&bytes[1..4]);

        let packet = Aes67RtpPacket::new(
            RtpHeader::new(98, 0, 0, 0),
            payload.freeze(),
        );

        let decoded: Vec<i32> = packet.samples_24bit().collect();
        assert_eq!(decoded[0], 0x7FFFFF);
    }
}