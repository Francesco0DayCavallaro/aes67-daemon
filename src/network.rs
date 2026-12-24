use crate::config::NetworkConfig;
use crate::error::{Aes67Error, Result};
use crate::rtp::{Aes67RtpPacket, RtpHeader, RtpSession, RTP_PAYLOAD_TYPE_L24_48K_STEREO};
use crate::rtcp::{RtcpReceiverReport, RtcpSenderReport, ReceiverReportBlock, ntp_now, rtcp_interval};
use crate::ring_buffer::SharedAudioRingBuffer;
use bytes::Bytes;
use socket2::{Domain, Protocol, Socket, Type};
use std::net::{Ipv4Addr, SocketAddr, UdpSocket};
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};
use tokio::net::UdpSocket as TokioUdpSocket;
use tokio::sync::mpsc;
use tokio::task::JoinHandle;
use tracing::{debug, error, info, warn};

/// Network engine for AES67 RTP/RTCP multicast
pub struct NetworkEngine {
    config: NetworkConfig,
    rtp_socket: Arc<TokioUdpSocket>,
    rtcp_socket: Option<Arc<TokioUdpSocket>>,
    session: Arc<parking_lot::Mutex<RtpSession>>,
    ssrc: u32,
    running: Arc<AtomicBool>,
    stats_tx: mpsc::Sender<NetworkStats>,
    _rx_task: JoinHandle<()>,
    _rtcp_task: Option<JoinHandle<()>>,
}

#[derive(Debug, Clone, Copy)]
pub struct NetworkStats {
    pub packets_sent: u64,
    pub packets_received: u64,
    pub octets_sent: u64,
    pub octets_received: u64,
    pub overruns: u64,
    pub underruns: u64,
    pub jitter_ms: f64,
    pub rtcp_interval_ms: u64,
}

impl NetworkEngine {
    /// Create and start the network engine
    pub async fn new(
        config: NetworkConfig,
        audio_buffer: SharedAudioRingBuffer,
        stats_tx: mpsc::Sender<NetworkStats>,
    ) -> Result<Self> {
        let ssrc = rand::random::<u32>() | 0x80000000; // Set MSB to indicate locally generated
        let session = Arc::new(parking_lot::Mutex::new(RtpSession::new(
            ssrc,
            config.audio.samples_per_packet as u32,
        )));

        // Create RTP socket
        let rtp_socket = create_multicast_socket(
            config.interface_ip,
            config.rtp_port,
            config.multicast_group,
            config.ttl,
            config.rx_buffer_size,
            config.tx_buffer_size,
        ).await?;

        // Create RTCP socket if enabled
        let rtcp_socket = if config.enable_rtcp {
            Some(create_multicast_socket(
                config.interface_ip,
                config.rtcp_port,
                config.multicast_group,
                config.ttl,
                64 * 1024,
                64 * 1024,
            ).await?)
        } else {
            None
        };

        let running = Arc::new(AtomicBool::new(true));
        let running_rx = running.clone();
        let running_rtcp = running.clone();

        // RTP receive task
        let rtp_socket_clone = rtp_socket.clone();
        let session_clone = session.clone();
        let audio_buffer_clone = audio_buffer.clone();
        let config_clone = config.clone();

        let _rx_task = tokio::spawn(async move {
            rtp_receive_loop(
                rtp_socket_clone,
                session_clone,
                audio_buffer_clone,
                config_clone,
                running_rx,
            ).await;
        });

        // RTCP task
        let _rtcp_task = if let Some(rtcp_sock) = rtcp_socket.clone() {
            let session_clone = session.clone();
            let ssrc = ssrc;
            let config_clone = config.clone();
            let rtp_socket_for_rtcp = rtp_socket.clone();

            Some(tokio::spawn(async move {
                rtcp_loop(
                    rtcp_sock,
                    rtp_socket_for_rtcp,
                    session_clone,
                    ssrc,
                    config_clone,
                    running_rtcp,
                ).await;
            }))
        } else {
            None
        };

        Ok(Self {
            config,
            rtp_socket,
            rtcp_socket,
            session,
            ssrc,
            running,
            stats_tx,
            _rx_task,
            _rtcp_task,
        })
    }

    /// Send audio frames via RTP
    pub async fn send_frames(&self, frames: &[i32]) -> Result<usize> {
        let mut session = self.session.lock();
        let marker = false; // Only set on talkspurt boundaries for audio
        let header = session.next_packet_header(marker);

        // Convert frames to 24-bit payload
        let mut payload = bytes::BytesMut::with_capacity(frames.len() * 3);
        for &sample in frames {
            let clamped = sample.clamp(-0x800000, 0x7FFFFF);
            let bytes = (clamped as u32).to_be_bytes();
            payload.extend_from_slice(&bytes[1..4]);
        }

        let packet = Aes67RtpPacket::new(header, payload.freeze());
        let data = packet.encode();

        let sent = self.rtp_socket.send_to(&data, self.config.rtp_socket_addr()).await?;
        session.octets_sent += sent as u64;

        Ok(sent)
    }

    /// Get current session statistics
    pub fn stats(&self) -> NetworkStats {
        let session = self.session.lock();
        NetworkStats {
            packets_sent: session.packets_sent,
            packets_received: session.packets_received,
            octets_sent: session.octets_sent,
            octets_received: session.octets_received,
            overruns: 0, // Would need to get from audio buffer
            underruns: 0,
            jitter_ms: session.jitter / 1000.0, // Convert to ms
            rtcp_interval_ms: 5000,
        }
    }

    /// Get SSRC
    pub fn ssrc(&self) -> u32 {
        self.ssrc
    }

    /// Shutdown the network engine
    pub async fn shutdown(&self) {
        self.running.store(false, Ordering::Release);
        // Tasks will exit on their next iteration
    }
}

/// Create a UDP socket configured for multicast
async fn create_multicast_socket(
    interface_ip: Ipv4Addr,
    port: u16,
    multicast_group: Ipv4Addr,
    ttl: u8,
    rx_buffer: usize,
    tx_buffer: usize,
) -> Result<Arc<TokioUdpSocket>> {
    let socket = Socket::new(Domain::IPV4, Type::DGRAM, Some(Protocol::UDP))?;

    // Allow address reuse
    socket.set_reuse_address(true)?;

    // Bind to port on all interfaces (for multicast receive)
    let bind_addr: SocketAddr = SocketAddr::from((Ipv4Addr::UNSPECIFIED, port));
    socket.bind(&bind_addr.into())?;

    // Join multicast group
    let mreq = socket2::ipv4_multicast::MulticastRequest::new(multicast_group, interface_ip);
    socket.join_multicast_v4(&mreq)?;

    // Set multicast TTL
    socket.set_multicast_ttl_v4(ttl)?;

    // Set buffer sizes
    socket.set_recv_buffer_size(rx_buffer)?;
    socket.set_send_buffer_size(tx_buffer)?;

    // Set non-blocking
    socket.set_nonblocking(true)?;

    // Convert to tokio socket
    let std_socket: std::net::UdpSocket = socket.into();
    let tokio_socket = TokioUdpSocket::from_std(std_socket)?;

    Ok(Arc::new(tokio_socket))
}

/// RTP receive loop - runs on dedicated task
async fn rtp_receive_loop(
    socket: Arc<TokioUdpSocket>,
    session: Arc<parking_lot::Mutex<RtpSession>>,
    audio_buffer: SharedAudioRingBuffer,
    config: NetworkConfig,
    running: Arc<AtomicBool>,
) {
    let mut buf = vec![0u8; MAX_RTP_PACKET_SIZE];
    let sample_rate = config.audio.sample_rate;

    while running.load(Ordering::Acquire) {
        match socket.recv_from(&mut buf).await {
            Ok((len, src)) => {
                if len < crate::rtp::RTP_HEADER_SIZE {
                    continue;
                }

                let data = Bytes::copy_from_slice(&buf[..len]);
                let receive_time = Instant::now();

                match Aes67RtpPacket::decode(data) {
                    Ok(mut packet) => {
                        packet.receive_time = Some(receive_time);

                        // Update session stats
                        {
                            let mut sess = session.lock();
                            sess.update_reception_stats(packet.header.sequence, receive_time);
                            sess.octets_received += len as u64;
                        }

                        // Write to audio buffer
                        let samples: Vec<i32> = packet.samples_24bit().collect();
                        if !samples.is_empty() {
                            if let Err(e) = audio_buffer.try_write_exact(&samples) {
                                // Buffer full - this is expected during startup or congestion
                                debug!("Audio buffer overrun: {}", e);
                            }
                        }
                    }
                    Err(e) => {
                        debug!("RTP decode error from {}: {}", src, e);
                    }
                }
            }
            Err(e) => {
                if running.load(Ordering::Acquire) {
                    error!("RTP recv error: {}", e);
                    tokio::time::sleep(Duration::from_millis(10)).await;
                }
            }
        }
    }
}

/// RTCP loop - sends periodic receiver/sender reports
async fn rtcp_loop(
    rtcp_socket: Arc<TokioUdpSocket>,
    rtp_socket: Arc<TokioUdpSocket>,
    session: Arc<parking_lot::Mutex<RtpSession>>,
    ssrc: u32,
    config: NetworkConfig,
    running: Arc<AtomicBool>,
) {
    let mut interval = Duration::from_secs(5);
    let mut last_sent = Instant::now();
    let cname = format!("aes67-{}@{}", ssrc, config.interface_ip);

    while running.load(Ordering::Acquire) {
        let now = Instant::now();
        if now.duration_since(last_sent) >= interval {
            let (sr, rr) = {
                let sess = session.lock();
                let ntp_ts = ntp_now();
                let rtcp_interval_ms = rtcp_interval(
                    10, // estimated members
                    1,  // we are a sender
                    true,
                    100.0, // avg rtcp size
                    1_000_000.0, // 1 Mbps estimate
                );
                interval = Duration::from_secs_f64(rtcp_interval_ms);

                // Build sender report (we are a sender)
                let mut sr = RtcpSenderReport::new(
                    ssrc,
                    ntp_ts,
                    sess.timestamp,
                    sess.packets_sent as u32,
                    sess.octets_sent as u32,
                );

                // Add report block for our own reception (if receiving)
                if sess.packets_received > 0 {
                    sr.add_report(ReceiverReportBlock {
                        ssrc,
                        fraction_lost: 0,
                        cumulative_lost: 0,
                        extended_high_seq: sess.max_sequence as u32 | (sess.cycles & 0xFFFF0000),
                        jitter: sess.jitter as u32,
                        lsr: 0,
                        dlsr: 0,
                    });
                }

                // Build receiver report for other sources
                let mut rr = RtcpReceiverReport::new(ssrc);

                (sr, rr)
            };

            // Send SR
            let sr_data = sr.encode();
            if let Err(e) = rtcp_socket.send_to(&sr_data, config.rtcp_socket_addr()).await {
                warn!("RTCP SR send error: {}", e);
            }

            // Send RR
            let rr_data = rr.encode();
            if let Err(e) = rtcp_socket.send_to(&rr_data, config.rtcp_socket_addr()).await {
                warn!("RTCP RR send error: {}", e);
            }

            // Send SDES
            let sdes = crate::rtcp::RtcpSdes::new(ssrc, &cname);
            let sdes_data = sdes.encode();
            if let Err(e) = rtcp_socket.send_to(&sdes_data, config.rtcp_socket_addr()).await {
                warn!("RTCP SDES send error: {}", e);
            }

            last_sent = now;
        }

        // Sleep a bit to avoid busy loop
        tokio::time::sleep(Duration::from_millis(100)).await;
    }
}

const MAX_RTP_PACKET_SIZE: usize = 1500;

#[cfg(test)]
mod tests {
    use super::*;
    use crate::config::NetworkConfig;

    #[tokio::test]
    async fn test_multicast_socket_creation() {
        let config = NetworkConfig::default();
        let socket = create_multicast_socket(
            config.interface_ip,
            config.rtp_port + 100, // Use different port for test
            config.multicast_group,
            config.ttl,
            config.rx_buffer_size,
            config.tx_buffer_size,
        ).await;
        assert!(socket.is_ok());
    }
}