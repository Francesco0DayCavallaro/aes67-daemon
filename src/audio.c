#include "audio.h"
#include "ring_buffer.h"
#include "log.h"

#if defined(_WIN32)
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <combaseapi.h>
#else
#error "Audio module currently supports Windows (WASAPI) only"
#endif

#include <stdlib.h>
#include <string.h>

/* WASAPI usa formati a 32-bit float internamente; convertiamo da/verso i32 interleaved. */
#define WASAPI_FORMAT_FLOAT 1

#if defined(__MINGW32__) || defined(__MINGW64__)
/* MinGW-w64 non definisce le macro helper COM (es. IAudioClient_Initialize).
 * Chiamiamo la vtable direttamente: iface->lpVtbl->Method(iface, args). */
#define IMMDeviceEnumerator_GetDefaultAudioEndpoint(This, a, b, c) \
    ((This)->lpVtbl->GetDefaultAudioEndpoint(This, a, b, c))
#define IMMDeviceEnumerator_EnumAudioEndpoints(This, a, b, c) \
    ((This)->lpVtbl->EnumAudioEndpoints(This, a, b, c))
#define IMMDeviceEnumerator_Release(This) \
    ((This)->lpVtbl->Release(This))
#define IMMDevice_OpenPropertyStore(This, a, b) \
    ((This)->lpVtbl->OpenPropertyStore(This, a, b))
#define IMMDevice_GetId(This, a) \
    ((This)->lpVtbl->GetId(This, a))
#define IMMDevice_Activate(This, a, b, c, d) \
    ((This)->lpVtbl->Activate(This, a, b, c, d))
#define IMMDevice_Release(This) \
    ((This)->lpVtbl->Release(This))
#define IPropertyStore_GetValue(This, a, b) \
    ((This)->lpVtbl->GetValue(This, a, b))
#define IPropertyStore_Release(This) \
    ((This)->lpVtbl->Release(This))
#define IAudioClient_Initialize(This, a, b, c, d, e, f) \
    ((This)->lpVtbl->Initialize(This, a, b, c, d, e, f))
#define IAudioClient_GetBufferSize(This, a) \
    ((This)->lpVtbl->GetBufferSize(This, a))
#define IAudioClient_GetService(This, a, b) \
    ((This)->lpVtbl->GetService(This, a, b))
#define IAudioClient_SetEventHandle(This, a) \
    ((This)->lpVtbl->SetEventHandle(This, a))
#define IAudioClient_GetCurrentPadding(This, a) \
    ((This)->lpVtbl->GetCurrentPadding(This, a))
#define IAudioClient_Release(This) \
    ((This)->lpVtbl->Release(This))
#define IAudioClient_Start(This) \
    ((This)->lpVtbl->Start(This))
#define IAudioClient_Stop(This) \
    ((This)->lpVtbl->Stop(This))
#define IMMDeviceCollection_GetCount(This, a) \
    ((This)->lpVtbl->GetCount(This, a))
#define IMMDeviceCollection_Item(This, a, b) \
    ((This)->lpVtbl->Item(This, a, b))
#define IMMDeviceCollection_Release(This) \
    ((This)->lpVtbl->Release(This))
#define IAudioCaptureClient_GetNextPacketSize(This, a) \
    ((This)->lpVtbl->GetNextPacketSize(This, a))
#define IAudioCaptureClient_GetBuffer(This, a, b, c, d, e) \
    ((This)->lpVtbl->GetBuffer(This, a, b, c, d, e))
#define IAudioCaptureClient_ReleaseBuffer(This, a) \
    ((This)->lpVtbl->ReleaseBuffer(This, a))
#define IAudioCaptureClient_Release(This) \
    ((This)->lpVtbl->Release(This))
#define IAudioRenderClient_GetBuffer(This, a, b) \
    ((This)->lpVtbl->GetBuffer(This, a, b))
#define IAudioRenderClient_ReleaseBuffer(This, a, b) \
    ((This)->lpVtbl->ReleaseBuffer(This, a, b))
#define IAudioRenderClient_Release(This) \
    ((This)->lpVtbl->Release(This))
#endif

/* MinGW-w64 con GCC espande DEFINE_GUID a una mera dichiarazione
 * (DECLSPEC_SELECTANY non è supportato su oggetti inizializzati),
 * quindi definiamo qui i GUID COM usati direttamente da questo modulo. */
const IID IID_IMMDeviceEnumerator =
    { 0xa95664d2, 0x9614, 0x4f35, { 0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6 } };
const CLSID CLSID_MMDeviceEnumerator =
    { 0xbcde0395, 0xe52f, 0x467c, { 0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e } };
const IID IID_IAudioClient =
    { 0x1cb9ad4c, 0xdbfa, 0x4c32, { 0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2 } };
const IID IID_IAudioRenderClient =
    { 0xf294acfc, 0x3146, 0x4483, { 0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2 } };
const IID IID_IAudioCaptureClient =
    { 0xc8adbd64, 0xe71e, 0x48a0, { 0xa4, 0xde, 0x18, 0x5c, 0x39, 0x5c, 0xd3, 0x17 } };
const GUID KSDATAFORMAT_SUBTYPE_IEEE_FLOAT =
    { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

struct audio_device_t {
    int is_capture;
    IMMDeviceEnumerator *enumerator;
    IMMDevice *device;
    IAudioClient *audio_client;
    IAudioCaptureClient *capture_client;
    IAudioRenderClient *render_client;
    ring_buffer_t *ring;
    HANDLE event;
    HANDLE thread;
    volatile int running;
    uint32_t sample_rate;
    uint16_t channels;
    uint16_t bit_depth;
    size_t buffer_frames;
    UINT32 device_buffer_frames; /* dimensione effettiva del buffer WASAPI (frame) */
    uint32_t frames_per_buffer;
    size_t sample_bytes;        /* byte per sample (es. 4 per float) */
    int format_is_float;
};

static void device_name_from_endpoint(IMMDevice *endpoint, char *name_out, size_t name_size,
                                      char *id_out, size_t id_size) {
    IPropertyStore *props = 0;
    if (IMMDevice_OpenPropertyStore(endpoint, STGM_READ, &props) == S_OK) {
        PROPVARIANT var;
        PropVariantInit(&var);
        if (IPropertyStore_GetValue(props, &PKEY_Device_FriendlyName, &var) == S_OK) {
            if (var.vt == VT_LPWSTR) {
                int n = WideCharToMultiByte(CP_UTF8, 0, var.pwszVal, -1,
                                            name_out, (int)name_size, 0, 0);
                if (n > 0 && (size_t)n < name_size) name_out[n - 1] = '\0';
                else { name_out[0] = '\0'; }
            }
            PropVariantClear(&var);
        }
        IPropertyStore_Release(props);
    }

    LPWSTR id_str = 0;
    if (IMMDevice_GetId(endpoint, &id_str) == S_OK) {
        int n = WideCharToMultiByte(CP_UTF8, 0, id_str, -1,
                                    id_out, (int)id_size, 0, 0);
        if (n > 0 && (size_t)n < id_size) id_out[n - 1] = '\0';
        else { id_out[0] = '\0'; }
        CoTaskMemFree(id_str);
    }
}

/* ---------------- Capture thread ---------------- */

static DWORD WINAPI capture_thread_proc(LPVOID param) {
    audio_device_t *dev = (audio_device_t *)param;

    while (dev->running) {
        DWORD wait = WaitForSingleObject(dev->event, 100);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_TIMEOUT) {
            continue;
        }

        /* Quanti frame sono disponibili? GetNextPacketSize restituisce FRAME. */
        UINT32 packet_len = 0;
        HRESULT hr = IAudioCaptureClient_GetNextPacketSize(dev->capture_client, &packet_len);
        if (FAILED(hr) || packet_len == 0) {
            continue;
        }

        /* Un solo GetBuffer: estrae il puntatore al buffer e conferma il numero di frame. */
        BYTE *capture_buf = 0;
        UINT32 packet_length = packet_len;
        DWORD flags = 0;
        UINT64 dev_pos = 0, qpc_pos = 0;
        hr = IAudioCaptureClient_GetBuffer(dev->capture_client,
                                           &capture_buf, &packet_length,
                                           &flags, &dev_pos, &qpc_pos);
        if (FAILED(hr) || !capture_buf || packet_length == 0) {
            continue;
        }

        /* GetBuffer restituisce FRAME (non byte). */
        size_t frame_count = packet_length;
        size_t sample_count = frame_count * dev->channels;

        /* WASAPI capture restituisce float; convertiamo in i32 interleaved */
        int32_t *tmp = (int32_t *)malloc(sample_count * sizeof(int32_t));
        if (tmp) {
            float *src = (float *)capture_buf;
            for (size_t i = 0; i < sample_count; i++) {
                float f = src[i];
                if (f > 1.0f) f = 1.0f;
                if (f < -1.0f) f = -1.0f;
                tmp[i] = (int32_t)(f * 2147483647.0f);
            }
            rb_write(dev->ring, tmp, frame_count);
            free(tmp);
        }

        IAudioCaptureClient_ReleaseBuffer(dev->capture_client, packet_length);
    }
    return 0;
}

/* ---------------- Playback thread ---------------- */

static DWORD WINAPI playback_thread_proc(LPVOID param) {
    audio_device_t *dev = (audio_device_t *)param;

    while (dev->running) {
        /* Event-driven: attesa sul dev->event impostato da SetEventHandle,
         * invece di polling con Sleep(1). */
        DWORD wait = WaitForSingleObject(dev->event, 100);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_TIMEOUT) {
            continue;
        }

        /* Quanto spazio c'è nel buffer di render WASAPI? Evita di scrivere oltre
         * la capacità e di sovrascrivere frame ancora da riprodurre. */
        UINT32 padding = 0;
        if (IAudioClient_GetCurrentPadding(dev->audio_client, &padding) != S_OK) {
            continue;
        }
        UINT32 device_buffer_frames = dev->device_buffer_frames;
        UINT32 space_frames = (padding <= device_buffer_frames)
            ? (device_buffer_frames - padding) : 0;

        size_t frame_count = dev->frames_per_buffer;
        if ((UINT32)frame_count > space_frames) {
            /* Underrun di spazio: attendiamo il prossimo evento. */
            continue;
        }

        size_t sample_count = frame_count * dev->channels;
        int32_t *tmp = (int32_t *)malloc(sample_count * sizeof(int32_t));
        if (!tmp) continue;

        /* rb_read lavora in FRAME; i frame mancanti (underrun) vengono zero-padded
         * internamente da rb_read, quindi tmp e' sempre pronto per la conversione. */
        rb_read(dev->ring, tmp, frame_count);

        /* Converti i32 -> float per WASAPI render */
        BYTE *render_buf = 0;
        HRESULT hr = IAudioRenderClient_GetBuffer(dev->render_client,
                                                  (UINT32)frame_count, &render_buf);
        if (SUCCEEDED(hr) && render_buf) {
            float *dst = (float *)render_buf;
            for (size_t i = 0; i < sample_count; i++) {
                dst[i] = (float)tmp[i] / 2147483647.0f;
            }
            IAudioRenderClient_ReleaseBuffer(dev->render_client, (UINT32)frame_count, 0);
        }

        free(tmp);
    }
    return 0;
}

/* ---------------- Public API ---------------- */

static audio_device_t *audio_open_common(int is_capture,
                                         const char *device_id,
                                         uint32_t sample_rate,
                                         uint16_t channels,
                                         uint16_t bit_depth,
                                         size_t buffer_frames) {
    HRESULT hr;

    hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        log_printf(LOG_ERROR, "CoInitializeEx failed: 0x%08lx", (unsigned long)hr);
        return 0;
    }

    audio_device_t *dev = (audio_device_t *)calloc(1, sizeof(audio_device_t));
    if (!dev) {
        CoUninitialize();
        return 0;
    }

    dev->is_capture = is_capture;
    dev->sample_rate = sample_rate;
    dev->channels = channels;
    dev->bit_depth = bit_depth;
    dev->buffer_frames = buffer_frames;
    dev->sample_bytes = 4; /* float */
    dev->format_is_float = 1;
    dev->running = 0;
    dev->device_buffer_frames = 0;
    dev->frames_per_buffer = 0;
    dev->event = CreateEvent(0, FALSE, FALSE, 0);

    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, 0, CLSCTX_ALL,
                          &IID_IMMDeviceEnumerator, (void **)&dev->enumerator);
    if (FAILED(hr)) {
        log_printf(LOG_ERROR, "CoCreateInstance MMDeviceEnumerator failed: 0x%08lx",
                   (unsigned long)hr);
        audio_close(dev);
        return 0;
    }

    EDataFlow flow = is_capture ? eCapture : eRender;
    hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(dev->enumerator, flow,
                                                     eConsole, &dev->device);
    if (FAILED(hr)) {
        log_printf(LOG_ERROR, "GetDefaultAudioEndpoint failed: 0x%08lx",
                   (unsigned long)hr);
        audio_close(dev);
        return 0;
    }

    char name[256] = {0};
    char id[256] = {0};
    device_name_from_endpoint(dev->device, name, sizeof(name), id, sizeof(id));
    log_printf(LOG_INFO, "Audio endpoint: %s (%s)", name, id);

    hr = IMMDevice_Activate(dev->device, &IID_IAudioClient, CLSCTX_ALL, 0,
                            (void **)&dev->audio_client);
    if (FAILED(hr)) {
        log_printf(LOG_ERROR, "IAudioClient activate failed: 0x%08lx",
                   (unsigned long)hr);
        audio_close(dev);
        return 0;
    }

    /* Usa formato condiviso (shared mode) per semplicita e compatibilita */
    WAVEFORMATEXTENSIBLE wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wfx.Format.nChannels = channels;
    wfx.Format.nSamplesPerSec = sample_rate;
    wfx.Format.wBitsPerSample = 32; /* float container */
    wfx.Format.nBlockAlign = (wfx.Format.nChannels * wfx.Format.wBitsPerSample) / 8;
    wfx.Format.nAvgBytesPerSec = wfx.Format.nSamplesPerSec * wfx.Format.nBlockAlign;
    /* cbSize e' la dimensione della parte estensibile oltre WAVEFORMATEX: 22 byte. */
    wfx.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfx.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    wfx.Samples.wValidBitsPerSample = bit_depth;

    /* Calcola durata richiesta dal buffer fornito dall'utente (se presente). */
    UINT32 requested_frames = (UINT32)(buffer_frames > 0 ? buffer_frames : 480); /* default 10 ms @ 48 kHz */
    REFERENCE_TIME hnsBufferDuration =
        (REFERENCE_TIME)((double)requested_frames /
                         (double)sample_rate * 10000000.0);

    AUDCLNT_SHAREMODE share_mode = AUDCLNT_SHAREMODE_SHARED;
    DWORD stream_flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;

    if (is_capture) {
        hr = IAudioClient_Initialize(dev->audio_client, share_mode, stream_flags,
                                     hnsBufferDuration, 0, &wfx.Format, 0);
    } else {
        hr = IAudioClient_Initialize(dev->audio_client, share_mode, stream_flags,
                                     hnsBufferDuration, 0, &wfx.Format, 0);
    }

    if (FAILED(hr)) {
        log_printf(LOG_ERROR, "IAudioClient_Initialize failed: 0x%08lx",
                   (unsigned long)hr);
        audio_close(dev);
        return 0;
    }

    /* GetBufferSize DEVE essere chiamato DOPO Initialize (shared mode arrotonda il buffer). */
    UINT32 device_buffer_frames = 0;
    hr = IAudioClient_GetBufferSize(dev->audio_client, &device_buffer_frames);
    if (FAILED(hr)) {
        log_printf(LOG_ERROR, "GetBufferSize failed: 0x%08lx", (unsigned long)hr);
        audio_close(dev);
        return 0;
    }
    dev->device_buffer_frames = device_buffer_frames;

    if (buffer_frames == 0 || buffer_frames > device_buffer_frames) {
        dev->frames_per_buffer = device_buffer_frames / 2; /* meta buffer per bassa latenza */
    } else {
        dev->frames_per_buffer = (UINT32)buffer_frames;
    }

    dev->ring = rb_create(dev->buffer_frames > 0 ? dev->buffer_frames : device_buffer_frames,
                          channels);
    if (!dev->ring) {
        log_printf(LOG_ERROR, "Failed to create ring buffer for audio device");
        audio_close(dev);
        return 0;
    }

    if (is_capture) {
        hr = IAudioClient_GetService(dev->audio_client, &IID_IAudioCaptureClient,
                                     (void **)&dev->capture_client);
        if (FAILED(hr)) {
            log_printf(LOG_ERROR, "GetService IAudioCaptureClient failed: 0x%08lx",
                       (unsigned long)hr);
            audio_close(dev);
            return 0;
        }
    } else {
        hr = IAudioClient_GetService(dev->audio_client, &IID_IAudioRenderClient,
                                     (void **)&dev->render_client);
        if (FAILED(hr)) {
            log_printf(LOG_ERROR, "GetService IAudioRenderClient failed: 0x%08lx",
                       (unsigned long)hr);
            audio_close(dev);
            return 0;
        }
    }

    /* Associa event handle per callback event-driven */
    hr = IAudioClient_SetEventHandle(dev->audio_client, dev->event);
    if (FAILED(hr)) {
        log_printf(LOG_WARN, "SetEventHandle failed: 0x%08lx (using polling)",
                   (unsigned long)hr);
    }

    log_printf(LOG_INFO, "Audio device opened: %u Hz, %u ch, %u-bit, %u frames/buffer, device=%u frames",
               sample_rate, channels, bit_depth, dev->frames_per_buffer, device_buffer_frames);

    return dev;
}

audio_device_t *audio_open_capture(const char *device_id,
                                   uint32_t sample_rate,
                                   uint16_t channels,
                                   uint16_t bit_depth,
                                   size_t buffer_frames) {
    (void)device_id; /* default device for now; specific device selection in Phase 6 */
    return audio_open_common(1, device_id, sample_rate, channels, bit_depth, buffer_frames);
}

audio_device_t *audio_open_playback(const char *device_id,
                                    uint32_t sample_rate,
                                    uint16_t channels,
                                    uint16_t bit_depth,
                                    size_t buffer_frames) {
    (void)device_id;
    return audio_open_common(0, device_id, sample_rate, channels, bit_depth, buffer_frames);
}

void audio_close(audio_device_t *dev) {
    if (!dev) return;
    if (dev->running) audio_stop(dev);
    if (dev->capture_client) IAudioCaptureClient_Release(dev->capture_client);
    if (dev->render_client) IAudioRenderClient_Release(dev->render_client);
    if (dev->audio_client) IAudioClient_Release(dev->audio_client);
    if (dev->device) IMMDevice_Release(dev->device);
    if (dev->enumerator) IMMDeviceEnumerator_Release(dev->enumerator);
    if (dev->ring) rb_destroy(dev->ring);
    if (dev->event) CloseHandle(dev->event);
    if (dev->thread) CloseHandle(dev->thread);
    CoUninitialize();
    free(dev);
}

int audio_start(audio_device_t *dev) {
    if (!dev || dev->running) return -1;

    HRESULT hr = IAudioClient_Start(dev->audio_client);
    if (FAILED(hr)) {
        log_printf(LOG_ERROR, "IAudioClient_Start failed: 0x%08lx",
                   (unsigned long)hr);
        return -1;
    }

    dev->running = 1;
    if (dev->is_capture) {
        dev->thread = CreateThread(0, 0, capture_thread_proc, dev, 0, 0);
    } else {
        dev->thread = CreateThread(0, 0, playback_thread_proc, dev, 0, 0);
    }
    if (!dev->thread) {
        dev->running = 0;
        log_printf(LOG_ERROR, "CreateThread failed for audio device");
        return -1;
    }

    log_printf(LOG_INFO, "Audio device started (%s)",
               dev->is_capture ? "capture" : "playback");
    return 0;
}

int audio_stop(audio_device_t *dev) {
    if (!dev || !dev->running) return 0;

    dev->running = 0;
    if (dev->thread) {
        WaitForSingleObject(dev->thread, 5000);
        CloseHandle(dev->thread);
        dev->thread = 0;
    }

    IAudioClient_Stop(dev->audio_client);
    log_printf(LOG_INFO, "Audio device stopped (%s)",
               dev->is_capture ? "capture" : "playback");
    return 0;
}

/*
 * audio_capture_push: NO-OP.
 * Il thread di capture scrive i campioni catturati direttamente nel ring buffer
 * del device di capture (vedi capture_thread_proc). I campioni catturati si
 * prelevano con audio_capture_read(). Questa funzione esiste per completezza
 * dell'API ma non fa nulla: non c'è un caller esterno che "pusha" nella capture.
 */
int audio_capture_push(audio_device_t *dev, const int32_t *frames, size_t frame_count) {
    (void)dev; (void)frames; (void)frame_count;
    return 0;
}

/*
 * audio_playback_pull: scrive frame (interleaved i32, conteggio in FRAME non
 * in sample) nel ring buffer del device di playback. Il thread di playback
 * interno (playback_thread_proc) li preleva e li invia a WASAPI.
 * Restituisce i frame effettivamente scritti.
 *
 * Proprieta': il chiamante passa FRAME (es. samples_per_packet), non sample.
 * L'unita' e' coerente con rb_write / rb_read / rb_available_read.
 */
int audio_playback_pull(audio_device_t *dev, int32_t *frames, size_t frame_count) {
    if (!dev || !frames) return -1;
    return (int)rb_write(dev->ring, frames, frame_count);
}

int audio_capture_read(audio_device_t *dev, int32_t *frames, size_t frame_count) {
    if (!dev || !frames) return -1;
    /* Legge i campioni catturati dal ring buffer del device di capture (frame). */
    return (int)rb_read(dev->ring, frames, frame_count);
}

int audio_enumerate_devices(int is_capture, char ***names_out, char ***ids_out) {
    HRESULT hr;
    IMMDeviceEnumerator *enumerator = 0;
    IMMDeviceCollection *collection = 0;
    UINT count = 0;

    hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return 0;

    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, 0, CLSCTX_ALL,
                          &IID_IMMDeviceEnumerator, (void **)&enumerator);
    if (FAILED(hr)) { CoUninitialize(); return 0; }

    EDataFlow flow = is_capture ? eCapture : eRender;
    hr = IMMDeviceEnumerator_EnumAudioEndpoints(enumerator, flow,
                                                 DEVICE_STATE_ACTIVE, &collection);
    if (FAILED(hr)) {
        IMMDeviceEnumerator_Release(enumerator);
        CoUninitialize();
        return 0;
    }

    IMMDeviceCollection_GetCount(collection, &count);

    char **names = (char **)calloc(count, sizeof(char *));
    char **ids = (char **)calloc(count, sizeof(char *));
    if (!names || !ids) {
        free(names); free(ids);
        IMMDeviceCollection_Release(collection);
        IMMDeviceEnumerator_Release(enumerator);
        CoUninitialize();
        return 0;
    }

    for (UINT i = 0; i < count; i++) {
        IMMDevice *endpoint = 0;
        IMMDeviceCollection_Item(collection, i, &endpoint);
        if (!endpoint) continue;

        char name[256] = {0};
        char id[256] = {0};
        device_name_from_endpoint(endpoint, name, sizeof(name), id, sizeof(id));

        names[i] = _strdup(name);
        ids[i] = _strdup(id);

        IMMDevice_Release(endpoint);
    }

    *names_out = names;
    *ids_out = ids;

    IMMDeviceCollection_Release(collection);
    IMMDeviceEnumerator_Release(enumerator);
    CoUninitialize();

    return (int)count;
}

void audio_free_device_names(char **names, char **ids, int count) {
    if (names) {
        for (int i = 0; i < count; i++) free(names[i]);
        free(names);
    }
    if (ids) {
        for (int i = 0; i < count; i++) free(ids[i]);
        free(ids);
    }
}
