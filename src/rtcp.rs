use bytes::{Buf, BufMut, Bytes, BytesMut};
use crate::error::{Aes67Error, Result};
use std::net::SocketAddr;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

/// RTCP Packet Types (RFC 3550)
pub const RTCP_SR: u8 = 200;   // Sender Report
pub const RTCP_RR: u8 = 201;   // Receiver Report
pub const RTCP_SDES: u8 = 202; // Source Description
pub const RTCP_BYE: u8 = 203;  // Goodbye
pub const RTCP_APP: u8 = 204;  // Application-defined

/// RTCP Common Header
#[derive(Debug, Clone, Copy)]
#[repr(C, packed)]
pub struct RtcpHeader {
    pub v_p_rc: u8,      // Version(2) | Padding(1) | RC(5)
    pub packet_type: u8, // Packet type
    pub length: u16,     // Length in 32-bit words minus 1
}

impl RtcpHeader {
    pub fn new(packet_type: u8, rc: u8, length_words: u16) -> Self {
        Self {
            v_p_rc: (2 << 6) | (rc & 0x1F),
            packet_type,
            length: length_words,
        }
    }

    pub fn version(&self) -> u8 {
        self.v_p_rc >> 6
    }

    pub fn padding(&self) -> bool {
        (self.v_p_rc & 0x20) != 0
    }

    pub fn rc(&self) -> u8 {
        self.v_p_rc & 0x1F
    }

    pub fn encode(&self, buf: &mut BytesMut) {
        buf.put_u8(self.v_p_rc);
        buf.put_u8(self.packet_type);
        buf.put_u16(self.length);
    }

    pub fn decode(buf: &mut Bytes) -> Result<Self> {
        if buf.remaining() < 4 {
            return Err(Aes67Error::RtcpParse("Buffer too small for RTCP header".into()));
        }
        let v_p_rc = buf.get_u8();
        let packet_type = buf.get_u8();
        let length = buf.get_u16();

        if (v_p_rc >> 6) != 2 {
            return Err(Aes67Error::RtcpParse(format!("Invalid RTCP version: {}", v_p_rc >> 6)));
        }

        Ok(Self {
            v_p_rc,
            packet_type,
            length,
        })
    }
}

/// Sender Report (SR) - RFC 3550 Section 6.4.1
#[derive(Debug, Clone)]
pub struct RtcpSenderReport {
    pub header: RtcpHeader,
    pub ssrc: u32,
    pub ntp_timestamp: u64,      // NTP timestamp (64-bit)
    pub rtp_timestamp: u32,      // RTP timestamp
    pub sender_packet_count: u32,
    pub sender_octet_count: u32,
    pub reports: Vec<ReceiverReportBlock>,
}

#[derive(Debug, Clone, Copy)]
pub struct ReceiverReportBlock {
    pub ssrc: u32,
    pub fraction_lost: u8,
    pub cumulative_lost: i32,    // 24-bit signed
    pub extended_high_seq: u32,
    pub jitter: u32,
    pub lsr: u32,                // Last SR timestamp
    pub dlsr: u32,               // Delay since last SR
}

impl RtcpSenderReport {
    pub fn new(ssrc: u32, ntp_timestamp: u64, rtp_timestamp: u32,
               packet_count: u32, octet_count: u32) -> Self {
        Self {
            header: RtcpHeader::new(RTCP_SR, 0, 6), // 6 = (28 bytes / 4) - 1
            ssrc,
            ntp_timestamp,
            rtp_timestamp,
            sender_packet_count: packet_count,
            sender_octet_count: octet_count,
            reports: Vec::new(),
        }
    }

    pub fn add_report(&mut self, report: ReceiverReportBlock) {
        self.reports.push(report);
        // Update header length: 6 + 6 * reports (each report block is 24 bytes = 6 words)
        self.header.length = 6 + (self.reports.len() as u16 * 6);
    }

    pub fn encode(&self) -> Bytes {
        let mut buf = BytesMut::new();
        self.header.encode(&mut buf);
        buf.put_u32(self.ssrc);
        buf.put_u64(self.ntp_timestamp);
        buf.put_u32(self.rtp_timestamp);
        buf.put_u32(self.sender_packet_count);
        buf.put_u32(self.sender_octet_count);

        for report in &self.reports {
            buf.put_u32(report.ssrc);
            buf.put_u8(report.fraction_lost);
            // 24-bit cumulative lost (sign-extended)
            let lost_bytes = (report.cumulative_lost as u32).to_be_bytes();
            buf.put_slice(&lost_bytes[1..4]);
            buf.put_u32(report.extended_high_seq);
            buf.put_u32(report.jitter);
            buf.put_u32(report.lsr);
            buf.put_u32(report.dlsr);
        }

        buf.freeze()
    }

    pub fn decode(data: Bytes) -> Result<Self> {
        let mut buf = data;
        let header = RtcpHeader::decode(&mut buf)?;

        if header.packet_type != RTCP_SR {
            return Err(Aes67Error::RtcpParse("Not a Sender Report".into()));
        }

        if buf.remaining() < 20 {
            return Err(Aes67Error::RtcpParse("SR too short".into()));
        }

        let ssrc = buf.get_u32();
        let ntp_timestamp = buf.get_u64();
        let rtp_timestamp = buf.get_u32();
        let sender_packet_count = buf.get_u32();
        let sender_octet_count = buf.get_u32();

        let mut reports = Vec::new();
        for _ in 0..header.rc() {
            if buf.remaining() < 24 {
                return Err(Aes67Error::RtcpParse("Report block too short".into()));
            }
            let ssrc = buf.get_u32();
            let fraction_lost = buf.get_u8();
            let mut lost_bytes = [0u8; 4];
            buf.copy_to_slice(&mut lost_bytes[1..4]);
            let cumulative_lost = i32::from_be_bytes(lost_bytes);
            let extended_high_seq = buf.get_u32();
            let jitter = buf.get_u32();
            let lsr = buf.get_u32();
            let dlsr = buf.get_u32();

            reports.push(ReceiverReportBlock {
                ssrc,
                fraction_lost,
                cumulative_lost,
                extended_high_seq,
                jitter,
                lsr,
                dlsr,
            });
        }

        Ok(Self {
            header,
            ssrc,
            ntp_timestamp,
            rtp_timestamp,
            sender_packet_count,
            sender_octet_count,
            reports,
        })
    }
}

/// Receiver Report (RR) - RFC 3550 Section 6.4.2
#[derive(Debug, Clone)]
pub struct RtcpReceiverReport {
    pub header: RtcpHeader,
    pub ssrc: u32,
    pub reports: Vec<ReceiverReportBlock>,
}

impl RtcpReceiverReport {
    pub fn new(ssrc: u32) -> Self {
        Self {
            header: RtcpHeader::new(RTCP_RR, 0, 1), // 1 = (8 bytes / 4) - 1
            ssrc,
            reports: Vec::new(),
        }
    }

    pub fn add_report(&mut self, report: ReceiverReportBlock) {
        self.reports.push(report);
        self.header.v_p_rc = (2 << 6) | (self.reports.len() as u8 & 0x1F);
        self.header.length = 1 + (self.reports.len() as u16 * 6);
    }

    pub fn encode(&self) -> Bytes {
        let mut buf = BytesMut::new();
        self.header.encode(&mut buf);
        buf.put_u32(self.ssrc);

        for report in &self.reports {
            buf.put_u32(report.ssrc);
            buf.put_u8(report.fraction_lost);
            let lost_bytes = (report.cumulative_lost as u32).to_be_bytes();
            buf.put_slice(&lost_bytes[1..4]);
            buf.put_u32(report.extended_high_seq);
            buf.put_u32(report.jitter);
            buf.put_u32(report.lsr);
            buf.put_u32(report.dlsr);
        }

        buf.freeze()
    }

    pub fn decode(data: Bytes) -> Result<Self> {
        let mut buf = data;
        let header = RtcpHeader::decode(&mut buf)?;

        if header.packet_type != RTCP_RR {
            return Err(Aes67Error::RtcpParse("Not a Receiver Report".into()));
        }

        if buf.remaining() < 4 {
            return Err(Aes67Error::RtcpParse("RR too short".into()));
        }

        let ssrc = buf.get_u32();
        let mut reports = Vec::new();

        for _ in 0..header.rc() {
            if buf.remaining() < 24 {
                return Err(Aes67Error::RtcpParse("Report block too short".into()));
            }
            let ssrc = buf.get_u32();
            let fraction_lost = buf.get_u8();
            let mut lost_bytes = [0u8; 4];
            buf.copy_to_slice(&mut lost_bytes[1..4]);
            let cumulative_lost = i32::from_be_bytes(lost_bytes);
            let extended_high_seq = buf.get_u32();
            let jitter = buf.get_u32();
            let lsr = buf.get_u32();
            let dlsr = buf.get_u32();

            reports.push(ReceiverReportBlock {
                ssrc,
                fraction_lost,
                cumulative_lost,
                extended_high_seq,
                jitter,
                lsr,
                dlsr,
            });
        }

        Ok(Self {
            header,
            ssrc,
            reports,
        })
    }
}

/// SDES (Source Description) - RFC 3550 Section 6.5
/// Encoding is implemented; decoding is not (add `RtcpSdes::decode` when needed).
#[derive(Debug, Clone)]
pub struct RtcpSdes {
    pub header: RtcpHeader,
    pub chunks: Vec<SdesChunk>,
}

#[derive(Debug, Clone)]
pub struct SdesChunk {
    pub ssrc: u32,
    pub items: Vec<SdesItem>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub enum SdesType {
    End = 0,
    CName = 1,
    Name = 2,
    Email = 3,
    Phone = 4,
    Loc = 5,
    Tool = 6,
    Note = 7,
    Priv = 8,
}

#[derive(Debug, Clone)]
pub struct SdesItem {
    pub sdes_type: SdesType,
    pub data: Bytes,
}

impl RtcpSdes {
    pub fn new(ssrc: u32, cname: &str) -> Self {
        let mut chunk = SdesChunk {
            ssrc,
            items: Vec::new(),
        };
        // SDES item length is a single byte; clamp to 255 to avoid silent truncation.
        let cname_bytes = cname.as_bytes();
        let cname_len = cname_bytes.len().min(255);
        chunk.items.push(SdesItem {
            sdes_type: SdesType::CName,
            data: Bytes::copy_from_slice(&cname_bytes[..cname_len]),
        });
        chunk.items.push(SdesItem {
            sdes_type: SdesType::Tool,
            data: Bytes::copy_from_slice(b"AES67-Daemon/0.1"),
        });
        chunk.items.push(SdesItem {
            sdes_type: SdesType::End,
            data: Bytes::new(),
        });

        // Calculate length: 4 (ssrc) + sum(2 + len) for each item, padded to 32-bit
        let mut len_words = 1; // SSRC
        for item in &chunk.items {
            len_words += (2 + item.data.len() + 3) / 4;
        }

        Self {
            header: RtcpHeader::new(RTCP_SDES, 1, (len_words - 1) as u16),
            chunks: vec![chunk],
        }
    }

    pub fn encode(&self) -> Bytes {
        let mut buf = BytesMut::new();
        self.header.encode(&mut buf);

        for chunk in &self.chunks {
            buf.put_u32(chunk.ssrc);
            for item in &chunk.items {
                // SDES item data length is a single byte; clamp to 255.
                let data_len = item.data.len().min(255);
                buf.put_u8(item.sdes_type as u8);
                buf.put_u8(data_len as u8);
                buf.extend_from_slice(&item.data[..data_len]);
                // Pad to 32-bit boundary
                let pad = (4 - ((2 + data_len) % 4)) % 4;
                buf.put_bytes(0, pad);
            }
        }

        buf.freeze()
    }
}

/// BYE packet - RFC 3550 Section 6.6
/// Encoding is implemented; decoding is not (add `RtcpBye::decode` when needed).
#[derive(Debug, Clone)]
pub struct RtcpBye {
    pub header: RtcpHeader,
    pub ssrcs: Vec<u32>,
    pub reason: Option<String>,
}

impl RtcpBye {
    pub fn new(ssrcs: Vec<u32>, reason: Option<String>) -> Self {
        // RC field is 5 bits; cap SSRC count at 31.
        let ssrc_count = ssrcs.len().min(31);
        let reason_len = reason.as_ref().map(|r| r.len().min(255)).unwrap_or(0);
        let len_words = 1 + ssrc_count + (reason_len + 3) / 4;
        Self {
            header: RtcpHeader::new(RTCP_BYE, ssrc_count as u8, (len_words - 1) as u16),
            ssrcs: ssrcs.into_iter().take(ssrc_count).collect(),
            reason: reason.map(|r| r[..r.len().min(255)].to_string()),
        }
    }

    pub fn encode(&self) -> Bytes {
        let mut buf = BytesMut::new();
        self.header.encode(&mut buf);

        for ssrc in &self.ssrcs {
            buf.put_u32(*ssrc);
        }

        if let Some(reason) = &self.reason {
            // Reason length is a single byte; clamped to 255 in RtcpBye::new.
            let bytes = reason.as_bytes();
            buf.put_u8(bytes.len() as u8);
            buf.extend_from_slice(bytes);
            let pad = (4 - ((1 + bytes.len()) % 4)) % 4;
            buf.put_bytes(0, pad);
        }

        buf.freeze()
    }
}

/// NTP timestamp utilities
pub fn ntp_now() -> u64 {
    let now = SystemTime::now().duration_since(UNIX_EPOCH).unwrap();
    let secs = now.as_secs() + 0x83AA7E80; // NTP epoch offset (1900-01-01 to 1970-01-01)
    let frac = (now.subsec_nanos() as u64 * 0x100000000) / 1_000_000_000;
    (secs << 32) | frac
}

pub fn ntp_to_duration(ntp: u64) -> Duration {
    if ntp == 0 {
        return Duration::ZERO;
    }
    let secs_since_1900 = ntp >> 32;
    // Guard against pre-1970 NTP timestamps (before the Unix epoch).
    if secs_since_1900 < 0x83AA7E80 {
        return Duration::ZERO;
    }
    let secs = secs_since_1900 - 0x83AA7E80;
    let frac = (ntp & 0xFFFFFFFF) as u64;
    let nanos = (frac * 1_000_000_000) / 0x100000000;
    Duration::new(secs, nanos as u32)
}

/// Calculate RTCP interval per RFC 3550 Section 6.2
pub fn rtcp_interval(
    members: u32,
    senders: u32,
    we_sent: bool,
    avg_rtcp_size: f64,
    bandwidth: f64,
) -> f64 {
    const MIN_RTCP_INTERVAL: f64 = 5.0; // seconds
    const RTCP_BW_FRACTION: f64 = 0.05; // 5% of session bandwidth

    let n = members as f64;
    let sender_fraction = if n > 0.0 { senders as f64 / n } else { 0.0 };

    let rtcp_bw = bandwidth * RTCP_BW_FRACTION;
    let sender_bw = rtcp_bw * sender_fraction;
    let receiver_bw = rtcp_bw * (1.0 - sender_fraction);

    let avg_size = avg_rtcp_size * 8.0; // Convert bytes to bits

    let t = if we_sent {
        if sender_bw > 0.0 {
            avg_size / sender_bw
        } else {
            MIN_RTCP_INTERVAL
        }
    } else {
        if receiver_bw > 0.0 {
            avg_size / receiver_bw
        } else {
            MIN_RTCP_INTERVAL
        }
    };

    // Add random variation: t * [0.5, 1.5]
    let random_factor = 0.5 + rand::random::<f64>();
    t.max(MIN_RTCP_INTERVAL) * random_factor
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_sr_encode_decode() {
        let mut sr = RtcpSenderReport::new(0x12345678, 0x123456789ABCDEF0, 0x1000, 100, 10000);
        sr.add_report(ReceiverReportBlock {
            ssrc: 0x87654321,
            fraction_lost: 0,
            cumulative_lost: 0,
            extended_high_seq: 200,
            jitter: 10,
            lsr: 0,
            dlsr: 0,
        });

        let encoded = sr.encode();
        let decoded = RtcpSenderReport::decode(encoded).unwrap();

        assert_eq!(sr.ssrc, decoded.ssrc);
        assert_eq!(sr.ntp_timestamp, decoded.ntp_timestamp);
        assert_eq!(sr.rtp_timestamp, decoded.rtp_timestamp);
        assert_eq!(sr.reports.len(), decoded.reports.len());
    }

    #[test]
    fn test_rr_encode_decode() {
        let mut rr = RtcpReceiverReport::new(0x12345678);
        rr.add_report(ReceiverReportBlock {
            ssrc: 0x87654321,
            fraction_lost: 1,
            cumulative_lost: 5,
            extended_high_seq: 200,
            jitter: 10,
            lsr: 0x12345678,
            dlsr: 1000,
        });

        let encoded = rr.encode();
        let decoded = RtcpReceiverReport::decode(encoded).unwrap();

        assert_eq!(rr.ssrc, decoded.ssrc);
        assert_eq!(rr.reports.len(), decoded.reports.len());
    }

    #[test]
    fn test_sdes_encode() {
        let sdes = RtcpSdes::new(0x12345678, "test@aes67.local");
        let encoded = sdes.encode();
        assert!(!encoded.is_empty());
    }

    #[test]
    fn test_ntp_conversion() {
        let ntp = ntp_now();
        let dur = ntp_to_duration(ntp);
        // Just verify it doesn't panic and produces reasonable values
        assert!(dur.as_secs() > 0);
    }

    #[test]
    fn test_rtcp_interval() {
        let interval = rtcp_interval(10, 2, true, 100.0, 1_000_000.0); // 1 Mbps
        assert!(interval >= 5.0);
    }
}