use crate::error::{Aes67Error, Result};
use std::sync::atomic::{AtomicUsize, AtomicBool, Ordering};
use std::sync::Arc;

/// Lock-free single-producer single-consumer ring buffer for audio frames
/// Optimized for 24-bit 48kHz stereo AES67 streams
pub struct AudioRingBuffer {
    /// Raw buffer storage (interleaved 24-bit samples in i32)
    buffer: Box<[i32]>,
    /// Buffer capacity in frames (not samples)
    capacity_frames: usize,
    /// Write index (producer)
    write_index: AtomicUsize,
    /// Read index (consumer)
    read_index: AtomicUsize,
    /// Number of channels
    channels: usize,
    /// Overrun counter
    overruns: AtomicUsize,
    /// Underrun counter
    underruns: AtomicUsize,
    /// Flag for initial fill
    initialized: AtomicBool,
    /// Target fill level (frames) before consumer starts
    target_fill_frames: usize,
}

impl AudioRingBuffer {
    /// Create a new ring buffer with given capacity in frames
    pub fn new(capacity_frames: usize, channels: usize) -> Self {
        let buffer = vec![0i32; capacity_frames * channels].into_boxed_slice();
        Self {
            buffer,
            capacity_frames,
            write_index: AtomicUsize::new(0),
            read_index: AtomicUsize::new(0),
            channels,
            overruns: AtomicUsize::new(0),
            underruns: AtomicUsize::new(0),
            initialized: AtomicBool::new(false),
            target_fill_frames: capacity_frames / 4, // Start at 25% fill
        }
    }

    /// Create from config
    pub fn from_config(config: &crate::config::AudioConfig) -> Self {
        Self::new(config.ring_buffer_frames, config.channels as usize)
    }

    /// Get buffer capacity in frames
    pub fn capacity_frames(&self) -> usize {
        self.capacity_frames
    }

    /// Get number of channels
    pub fn channels(&self) -> usize {
        self.channels
    }

    /// Get available frames for writing
    pub fn available_write(&self) -> usize {
        let read = self.read_index.load(Ordering::Acquire);
        let write = self.write_index.load(Ordering::Acquire);
        let used = write.saturating_sub(read);
        self.capacity_frames.saturating_sub(used)
    }

    /// Get available frames for reading
    pub fn available_read(&self) -> usize {
        let read = self.read_index.load(Ordering::Acquire);
        let write = self.write_index.load(Ordering::Acquire);
        write.saturating_sub(read)
    }

    /// Check if buffer is ready for consumption (initial fill reached)
    pub fn is_ready(&self) -> bool {
        self.initialized.load(Ordering::Acquire) || self.available_read() >= self.target_fill_frames
    }

    /// Mark buffer as initialized (consumer can start)
    pub fn mark_initialized(&self) {
        self.initialized.store(true, Ordering::Release);
    }

    /// Write frames to buffer (producer side)
    /// Returns number of frames actually written. The slice length must be a
    /// multiple of the channel count; otherwise nothing is written.
    pub fn write_frames(&self, frames: &[i32]) -> usize {
        if frames.len() % self.channels != 0 {
            return 0;
        }
        let frames_to_write = frames.len() / self.channels;
        let available = self.available_write();

        if frames_to_write > available {
            self.overruns.fetch_add(1, Ordering::Relaxed);
            // Write what we can
            let writable_frames = available;
            self.write_frames_internal(&frames[..writable_frames * self.channels]);
            writable_frames
        } else {
            self.write_frames_internal(frames);
            frames_to_write
        }
    }

    /// Internal write without bounds checking
    fn write_frames_internal(&self, frames: &[i32]) {
        let write_idx = self.write_index.load(Ordering::Acquire);
        let frame_stride = self.channels;
        let buf_len = self.buffer.len();

        // Write in two parts if wrapping
        let first_part = (self.capacity_frames - write_idx).min(frames.len() / frame_stride);
        let first_samples = first_part * frame_stride;

        // Copy first part
        let write_offset = write_idx * frame_stride;
        self.buffer[write_offset..write_offset + first_samples].copy_from_slice(&frames[..first_samples]);

        // Copy second part if wrapped
        if first_samples < frames.len() {
            let second_samples = frames.len() - first_samples;
            self.buffer[..second_samples].copy_from_slice(&frames[first_samples..]);
        }

        // Update write index
        let new_write = (write_idx + frames.len() / frame_stride) % self.capacity_frames;
        self.write_index.store(new_write, Ordering::Release);
    }

    /// Read frames from buffer (consumer side)
    /// Returns number of frames actually read. The slice length must be a
    /// multiple of the channel count; otherwise nothing is read.
    pub fn read_frames(&self, frames: &mut [i32]) -> usize {
        if frames.len() % self.channels != 0 {
            return 0;
        }
        let frames_to_read = frames.len() / self.channels;
        let available = self.available_read();

        if frames_to_read > available {
            self.underruns.fetch_add(1, Ordering::Relaxed);
            // Read what we can, zero the rest
            let readable_frames = available;
            self.read_frames_internal(&mut frames[..readable_frames * self.channels]);
            frames[readable_frames * self.channels..].fill(0);
            readable_frames
        } else {
            self.read_frames_internal(frames);
            frames_to_read
        }
    }

    /// Internal read without bounds checking
    fn read_frames_internal(&self, frames: &mut [i32]) {
        let read_idx = self.read_index.load(Ordering::Acquire);
        let frame_stride = self.channels;
        let buf_len = self.buffer.len();

        let first_part = (self.capacity_frames - read_idx).min(frames.len() / frame_stride);
        let first_samples = first_part * frame_stride;

        let read_offset = read_idx * frame_stride;
        frames[..first_samples].copy_from_slice(&self.buffer[read_offset..read_offset + first_samples]);

        if first_samples < frames.len() {
            let second_samples = frames.len() - first_samples;
            frames[first_samples..].copy_from_slice(&self.buffer[..second_samples]);
        }

        let new_read = (read_idx + frames.len() / frame_stride) % self.capacity_frames;
        self.read_index.store(new_read, Ordering::Release);
    }

    /// Try to write exactly the required frames, return error if not enough space
    pub fn try_write_exact(&self, frames: &[i32]) -> Result<()> {
        let needed = frames.len() / self.channels;
        if self.available_write() < needed {
            self.overruns.fetch_add(1, Ordering::Relaxed);
            return Err(Aes67Error::AudioBuffer("Buffer overrun".into()));
        }
        self.write_frames_internal(frames);
        Ok(())
    }

    /// Try to read exactly the required frames, return error if not enough data
    pub fn try_read_exact(&self, frames: &mut [i32]) -> Result<()> {
        let needed = frames.len() / self.channels;
        if self.available_read() < needed {
            self.underruns.fetch_add(1, Ordering::Relaxed);
            return Err(Aes67Error::AudioBuffer("Buffer underrun".into()));
        }
        self.read_frames_internal(frames);
        Ok(())
    }

    /// Get overrun count
    pub fn overruns(&self) -> usize {
        self.overruns.load(Ordering::Relaxed)
    }

    /// Get underrun count
    pub fn underruns(&self) -> usize {
        self.underruns.load(Ordering::Relaxed)
    }

    /// Reset counters
    pub fn reset_stats(&self) {
        self.overruns.store(0, Ordering::Relaxed);
        self.underruns.store(0, Ordering::Relaxed);
    }

    /// Clear buffer (reset indices)
    pub fn clear(&self) {
        self.write_index.store(0, Ordering::Release);
        self.read_index.store(0, Ordering::Release);
        self.initialized.store(false, Ordering::Release);
    }

    /// Get fill ratio (0.0 to 1.0)
    pub fn fill_ratio(&self) -> f32 {
        self.available_read() as f32 / self.capacity_frames as f32
    }

    /// Get current latency in frames
    pub fn latency_frames(&self) -> usize {
        self.available_read()
    }

    /// Get current latency in milliseconds
    pub fn latency_ms(&self, sample_rate: u32) -> f32 {
        self.latency_frames() as f32 * 1000.0 / sample_rate as f32
    }
}

/// Thread-safe wrapper for sharing between tasks
pub type SharedAudioRingBuffer = Arc<AudioRingBuffer>;

/// Ring buffer statistics for monitoring
#[derive(Debug, Clone, Copy)]
pub struct RingBufferStats {
    pub capacity_frames: usize,
    pub available_read: usize,
    pub available_write: usize,
    pub overruns: usize,
    pub underruns: usize,
    pub fill_ratio: f32,
    pub latency_ms: f32,
}

impl AudioRingBuffer {
    pub fn stats(&self, sample_rate: u32) -> RingBufferStats {
        RingBufferStats {
            capacity_frames: self.capacity_frames,
            available_read: self.available_read(),
            available_write: self.available_write(),
            overruns: self.overruns(),
            underruns: self.underruns(),
            fill_ratio: self.fill_ratio(),
            latency_ms: self.latency_ms(sample_rate),
        }
    }
}

/// Double-buffered ring buffer for seamless switching
pub struct DoubleBufferedRingBuffer {
    buffers: [SharedAudioRingBuffer; 2],
    active: AtomicUsize,
}

impl DoubleBufferedRingBuffer {
    pub fn new(capacity_frames: usize, channels: usize) -> Self {
        Self {
            buffers: [
                Arc::new(AudioRingBuffer::new(capacity_frames, channels)),
                Arc::new(AudioRingBuffer::new(capacity_frames, channels)),
            ],
            active: AtomicUsize::new(0),
        }
    }

    pub fn writer(&self) -> SharedAudioRingBuffer {
        Arc::clone(&self.buffers[self.active.load(Ordering::Acquire)])
    }

    pub fn reader(&self) -> SharedAudioRingBuffer {
        Arc::clone(&self.buffers[self.active.load(Ordering::Acquire)])
    }

    /// Swap buffers atomically
    pub fn swap(&self) {
        let current = self.active.load(Ordering::Acquire);
        let next = 1 - current;
        self.active.store(next, Ordering::Release);
        // Clear the new writer buffer
        self.buffers[next].clear();
    }

    pub fn stats(&self, sample_rate: u32) -> [RingBufferStats; 2] {
        [
            self.buffers[0].stats(sample_rate),
            self.buffers[1].stats(sample_rate),
        ]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn test_basic_write_read() {
        let rb = AudioRingBuffer::new(1024, 2);
        let data: Vec<i32> = (0..200).collect(); // 100 frames stereo
        let written = rb.write_frames(&data);
        assert_eq!(written, 100);

        let mut out = vec![0i32; 200];
        let read = rb.read_frames(&mut out);
        assert_eq!(read, 100);
        assert_eq!(data, out);
    }

    #[test]
    fn test_wraparound() {
        let rb = AudioRingBuffer::new(16, 2); // Small buffer
        let data: Vec<i32> = (0..32).collect(); // 16 frames
        rb.write_frames(&data);

        // Write more to force wrap
        let data2: Vec<i32> = (100..132).collect(); // 16 frames
        rb.write_frames(&data2);

        // Should read the second batch (first was overwritten)
        let mut out = vec![0i32; 32];
        rb.read_frames(&mut out);
        assert_eq!(out, data2);
    }

    #[test]
    fn test_overrun_underrun() {
        let rb = AudioRingBuffer::new(10, 2);
        // Fill buffer
        let data: Vec<i32> = (0..20).collect();
        rb.write_frames(&data); // 10 frames

        // Try to write more (overrun)
        rb.write_frames(&data);
        assert_eq!(rb.overruns(), 1);

        // Read all
        let mut out = vec![0i32; 20];
        rb.read_frames(&mut out);
        assert_eq!(rb.underruns(), 0);

        // Try to read more (underrun)
        rb.read_frames(&mut out);
        assert_eq!(rb.underruns(), 1);
    }

    #[test]
    fn test_try_write_exact() {
        let rb = AudioRingBuffer::new(10, 2);
        let data: Vec<i32> = (0..20).collect(); // 10 frames
        assert!(rb.try_write_exact(&data).is_ok());

        // Buffer full, should fail
        assert!(rb.try_write_exact(&data).is_err());
    }

    #[test]
    fn test_double_buffer_swap() {
        let db = DoubleBufferedRingBuffer::new(100, 2);
        let writer1 = db.writer();
        writer1.write_frames(&vec![1i32; 200]); // 100 frames

        db.swap();
        let writer2 = db.writer();
        writer2.write_frames(&vec![2i32; 200]);

        // Reader should see buffer 1 data
        let reader = db.reader();
        let mut out = vec![0i32; 200];
        reader.read_frames(&mut out);
        assert_eq!(out, vec![1i32; 200]);
    }
}