use anyhow::Result;
use serde::{Deserialize, Serialize};
use std::net::{IpAddr, Ipv4Addr, SocketAddr};
use std::path::PathBuf;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Config {
    pub network: NetworkConfig,
    pub audio: AudioConfig,
    pub ptp: PtpConfig,
    pub asio: AsioConfig,
    pub logging: LoggingConfig,
    pub control: ControlConfig,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct NetworkConfig {
    /// Multicast group for AES67 (default: 239.69.x.x per AES67)
    pub multicast_group: Ipv4Addr,
    /// UDP port for RTP (default: 5004 per AES67)
    pub rtp_port: u16,
    /// UDP port for RTCP (default: rtp_port + 1)
    pub rtcp_port: u16,
    /// Local interface IP to bind to
    pub interface_ip: Ipv4Addr,
    /// TTL for multicast packets
    pub ttl: u8,
    /// Buffer sizes
    pub rx_buffer_size: usize,
    pub tx_buffer_size: usize,
    /// Enable RTCP sender/receiver reports
    pub enable_rtcp: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AudioConfig {
    /// Sample rate (AES67: 48kHz)
    pub sample_rate: u32,
    /// Bit depth (AES67: 24-bit)
    pub bit_depth: u16,
    /// Number of channels (stereo = 2)
    pub channels: u16,
    /// Samples per RTP packet (AES67: typically 48 for 1ms @ 48kHz)
    pub samples_per_packet: usize,
    /// Ring buffer capacity in frames
    pub ring_buffer_frames: usize,
    /// Target latency in milliseconds
    pub target_latency_ms: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct PtpConfig {
    /// Enable PTPv2 synchronization
    pub enabled: bool,
    /// PTP domain number (0-127)
    pub domain: u8,
    /// Announce interval (log2 seconds, default: 1 = 2s)
    pub announce_interval: i8,
    /// Sync interval (log2 seconds, default: 0 = 1s)
    pub sync_interval: i8,
    /// Delay request interval (log2 seconds, default: 0 = 1s)
    pub delay_req_interval: i8,
    /// Priority 1 (default: 128)
    pub priority1: u8,
    /// Priority 2 (default: 128)
    pub priority2: u8,
    /// Interface for PTP
    pub interface_ip: Ipv4Addr,
    /// PTP multicast addresses
    pub ptp_event_port: u16,
    pub ptp_general_port: u16,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AsioConfig {
    /// Use ASIO (true) or WASAPI (false)
    pub use_asio: bool,
    /// ASIO driver name (if use_asio = true)
    pub driver_name: Option<String>,
    /// WASAPI device ID (if use_asio = false)
    pub wasapi_device_id: Option<String>,
    /// Preferred buffer size (frames)
    pub buffer_size: usize,
    /// Channel mapping: ASIO channel -> AES67 channel
    pub channel_map: Vec<u32>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct LoggingConfig {
    pub level: String,
    pub file_path: Option<PathBuf>,
    pub max_file_size_mb: u64,
    pub max_files: usize,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ControlConfig {
    /// Dante-like device name used for discovery/mDNS (default: "aes67-device").
    /// Mirrors config_control_t on the C side; schemas match field-for-field
    /// (C stores/loads JSON, this Rust side uses TOML).
    pub device_name: String,
    /// Dante-like domain name (default: "Default")
    pub domain_name: String,
    /// Negative latency offset in ms applied to PTP timestamps at playback
    /// (default: -5)
    pub offset_ms: i32,
}

impl Default for Config {
    fn default() -> Self {
        Self {
            network: NetworkConfig::default(),
            audio: AudioConfig::default(),
            ptp: PtpConfig::default(),
            asio: AsioConfig::default(),
            logging: LoggingConfig::default(),
            control: ControlConfig::default(),
        }
    }
}

impl Default for NetworkConfig {
    fn default() -> Self {
        Self {
            multicast_group: Ipv4Addr::new(239, 69, 1, 1),
            rtp_port: 5004,
            rtcp_port: 5005,
            interface_ip: Ipv4Addr::new(0, 0, 0, 0),
            ttl: 32,
            rx_buffer_size: 4 * 1024 * 1024,
            tx_buffer_size: 4 * 1024 * 1024,
            enable_rtcp: true,
        }
    }
}

impl Default for AudioConfig {
    fn default() -> Self {
        Self {
            sample_rate: 48000,
            bit_depth: 24,
            channels: 2,
            samples_per_packet: 48, // 1ms @ 48kHz
            ring_buffer_frames: 48000 * 2, // 2 seconds
            target_latency_ms: 5,
        }
    }
}

impl Default for PtpConfig {
    fn default() -> Self {
        Self {
            enabled: true,
            domain: 0,
            announce_interval: 1,   // 2 seconds
            sync_interval: 0,       // 1 second
            delay_req_interval: 0,  // 1 second
            priority1: 128,
            priority2: 128,
            interface_ip: Ipv4Addr::new(0, 0, 0, 0),
            ptp_event_port: 319,
            ptp_general_port: 320,
        }
    }
}

impl Default for AsioConfig {
    fn default() -> Self {
        Self {
            use_asio: false,
            driver_name: None,
            wasapi_device_id: None,
            buffer_size: 256,
            channel_map: vec![0, 1],
        }
    }
}

impl Default for LoggingConfig {
    fn default() -> Self {
        Self {
            level: "info".to_string(),
            file_path: None,
            max_file_size_mb: 10,
            max_files: 5,
        }
    }
}

impl Default for ControlConfig {
    fn default() -> Self {
        Self {
            device_name: "aes67-device".to_string(),
            domain_name: "Default".to_string(),
            offset_ms: -5,
        }
    }
}

impl Config {
    pub fn load_from_file(path: &str) -> Result<Self> {
        let content = std::fs::read_to_string(path)?;
        let config: Config = toml::from_str(&content)?;
        Ok(config)
    }

    pub fn save_to_file(&self, path: &str) -> Result<()> {
        let content = toml::to_string_pretty(self)?;
        std::fs::write(path, content)?;
        Ok(())
    }

    pub fn rtp_socket_addr(&self) -> SocketAddr {
        SocketAddr::new(IpAddr::V4(self.network.multicast_group), self.network.rtp_port)
    }

    pub fn rtcp_socket_addr(&self) -> SocketAddr {
        SocketAddr::new(IpAddr::V4(self.network.multicast_group), self.network.rtcp_port)
    }

    pub fn frame_size_bytes(&self) -> usize {
        (self.audio.channels as usize) * (self.audio.bit_depth as usize / 8)
    }

    pub fn packet_payload_size(&self) -> usize {
        self.audio.samples_per_packet * self.frame_size_bytes()
    }
}
