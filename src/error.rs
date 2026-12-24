use thiserror::Error;

#[derive(Error, Debug)]
pub enum Aes67Error {
    #[error("Network error: {0}")]
    Network(#[from] std::io::Error),

    #[error("Socket error: {0}")]
    Socket(String),

    #[error("RTP parsing error: {0}")]
    RtpParse(String),

    #[error("RTCP parsing error: {0}")]
    RtcpParse(String),

    #[error("PTPv2 error: {0}")]
    Ptp(String),

    #[error("Audio buffer error: {0}")]
    AudioBuffer(String),

    #[error("ASIO error: {0}")]
    Asio(String),

    #[error("WASAPI error: {0}")]
    Wasapi(String),

    #[error("Configuration error: {0}")]
    Config(String),

    #[error("Serialization error: {0}")]
    Serialization(#[from] serde_json::Error),

    #[error("TOML error: {0}")]
    Toml(#[from] toml::de::Error),

    #[error("Time error: {0}")]
    Time(String),

    #[error("Sample rate conversion error: {0}")]
    SampleRateConversion(String),

    #[error("Channel mapping error: {0}")]
    ChannelMapping(String),

    #[error("Shutdown requested")]
    Shutdown,
}

pub type Result<T> = std::result::Result<T, Aes67Error>;