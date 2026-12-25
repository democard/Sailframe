#include "harbor_video.h"
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <algorithm>
#include <atomic>
#include <cstring>

namespace sailframe::ui {
namespace {
template<typename T>
void safe_release(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

// Read-only IStream over mapped PE RT_RCDATA bytes (avoids copying the ~8 MB MP4).
class ResourceStream final : public IStream {
public:
    ResourceStream(const BYTE* data, DWORD size) : data_(data), size_(size) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ISequentialStream || riid == IID_IStream) {
            *out = static_cast<IStream*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs_;
        if (left == 0) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE Read(void* pv, ULONG cb, ULONG* pcbRead) override {
        if (!pv) return STG_E_INVALIDPOINTER;
        const ULONG remain = pos_ < size_ ? static_cast<ULONG>(size_ - pos_) : 0;
        const ULONG take = std::min(cb, remain);
        if (take > 0) {
            std::memcpy(pv, data_ + pos_, take);
            pos_ += take;
        }
        if (pcbRead) *pcbRead = take;
        return take == cb ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG*) override { return STG_E_ACCESSDENIED; }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* newPos) override {
        LONGLONG base = 0;
        if (origin == STREAM_SEEK_SET) base = 0;
        else if (origin == STREAM_SEEK_CUR) base = static_cast<LONGLONG>(pos_);
        else if (origin == STREAM_SEEK_END) base = static_cast<LONGLONG>(size_);
        else return STG_E_INVALIDFUNCTION;
        const LONGLONG next = base + move.QuadPart;
        if (next < 0) return STG_E_INVALIDFUNCTION;
        pos_ = static_cast<ULONGLONG>(next);
        if (newPos) newPos->QuadPart = pos_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* stat, DWORD) override {
        if (!stat) return STG_E_INVALIDPOINTER;
        std::memset(stat, 0, sizeof(*stat));
        stat->type = STGTY_STREAM;
        stat->cbSize.QuadPart = size_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IStream** out) override {
        if (!out) return STG_E_INVALIDPOINTER;
        auto* copy = new (std::nothrow) ResourceStream(data_, size_);
        if (!copy) return E_OUTOFMEMORY;
        copy->pos_ = pos_;
        *out = copy;
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    const BYTE* data_;
    DWORD size_;
    ULONGLONG pos_ = 0;
};
} // namespace

HarborVideo::~HarborVideo() {
    release();
}

void HarborVideo::close() {
    release();
    pixels_.shrink_to_fit();
}

void HarborVideo::release() {
    ready_ = false;
    raw_width_ = raw_height_ = 0;
    crop_x_ = crop_y_ = 0;
    width_ = height_ = 0;
    default_stride_ = 0;
    pixels_.clear();
    safe_release(reader_);
    safe_release(byte_stream_);
    safe_release(mem_stream_);
    if (mf_started_) {
        MFShutdown();
        mf_started_ = false;
    }
}

bool HarborVideo::update_media_format() {
    if (!reader_) return false;
    IMFMediaType* actual = nullptr;
    if (FAILED(reader_->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &actual)) || !actual)
        return false;

    UINT32 w = 0, h = 0;
    const HRESULT hr_size = MFGetAttributeSize(actual, MF_MT_FRAME_SIZE, &w, &h);
    UINT32 stride_u = 0;
    if (SUCCEEDED(actual->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride_u))) {
        default_stride_ = static_cast<LONG>(stride_u);
    } else {
        default_stride_ = static_cast<LONG>(w) * 4;
    }

    UINT32 cx = 0, cy = 0, vw = w, vh = h;
    MFVideoArea aperture{};
    UINT32 blob_size = 0;
    if (SUCCEEDED(actual->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE,
                                  reinterpret_cast<UINT8*>(&aperture), sizeof(aperture), &blob_size)) &&
        blob_size == sizeof(aperture) &&
        aperture.Area.cx > 0 && aperture.Area.cy > 0 &&
        aperture.OffsetX.value >= 0 && aperture.OffsetY.value >= 0 &&
        UINT32(aperture.OffsetX.value + aperture.Area.cx) <= w &&
        UINT32(aperture.OffsetY.value + aperture.Area.cy) <= h) {
        cx = UINT32(aperture.OffsetX.value);
        cy = UINT32(aperture.OffsetY.value);
        vw = UINT32(aperture.Area.cx);
        vh = UINT32(aperture.Area.cy);
    }
    safe_release(actual);

    if (FAILED(hr_size) || !w || !h || w > 4096 || h > 4096 || !vw || !vh)
        return false;

    raw_width_ = w;
    raw_height_ = h;
    crop_x_ = cx;
    crop_y_ = cy;
    width_ = vw;
    height_ = vh;
    const size_t needed = static_cast<size_t>(width_) * height_ * 4;
    if (pixels_.size() != needed) pixels_.assign(needed, 0);
    return true;
}

bool HarborVideo::open(HINSTANCE instance) {
    release();
    auto resource = FindResource(instance, MAKEINTRESOURCE(103), RT_RCDATA);
    if (!resource) return false;
    HGLOBAL loaded = LoadResource(instance, resource);
    const auto* data = loaded ? static_cast<const BYTE*>(LockResource(loaded)) : nullptr;
    const DWORD size = SizeofResource(instance, resource);
    if (!data || !size) return false;

    if (FAILED(MFStartup(MF_VERSION))) return false;
    mf_started_ = true;

    mem_stream_ = new (std::nothrow) ResourceStream(data, size);
    if (!mem_stream_) {
        release();
        return false;
    }
    if (FAILED(MFCreateMFByteStreamOnStream(mem_stream_, &byte_stream_))) {
        release();
        return false;
    }

    IMFAttributes* attrs = nullptr;
    if (SUCCEEDED(MFCreateAttributes(&attrs, 1))) {
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    }
    const HRESULT hr_reader = MFCreateSourceReaderFromByteStream(byte_stream_, attrs, &reader_);
    safe_release(attrs);
    if (FAILED(hr_reader) || !reader_) {
        release();
        return false;
    }

    reader_->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    reader_->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    IMFMediaType* out_type = nullptr;
    if (FAILED(MFCreateMediaType(&out_type))) {
        release();
        return false;
    }
    out_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out_type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    const HRESULT hr_type = reader_->SetCurrentMediaType(
        MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, out_type);
    safe_release(out_type);
    if (FAILED(hr_type) || !update_media_format()) {
        release();
        return false;
    }

    if (!read_sample(false)) {
        release();
        return false;
    }
    ready_ = true;
    return true;
}

bool HarborVideo::next_frame() {
    if (!ready_ || !reader_) return false;
    return read_sample(true);
}

bool HarborVideo::read_sample(bool allow_seek) {
    for (int attempt = 0; attempt < (allow_seek ? 4 : 3); ++attempt) {
        DWORD stream_index = 0, flags = 0;
        LONGLONG timestamp = 0;
        IMFSample* sample = nullptr;
        const HRESULT hr = reader_->ReadSample(
            MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &stream_index, &flags, &timestamp, &sample);
        if (FAILED(hr)) {
            safe_release(sample);
            return false;
        }
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            if (!update_media_format()) {
                safe_release(sample);
                return false;
            }
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            safe_release(sample);
            if (!allow_seek) return false;
            PROPVARIANT pos;
            PropVariantInit(&pos);
            pos.vt = VT_I8;
            pos.hVal.QuadPart = 0;
            const HRESULT hr_seek = reader_->SetCurrentPosition(GUID_NULL, pos);
            PropVariantClear(&pos);
            if (FAILED(hr_seek)) return false;
            continue;
        }
        if (!sample) continue;

        DWORD buffer_count = 0;
        sample->GetBufferCount(&buffer_count);
        IMFMediaBuffer* buffer = nullptr;
        const HRESULT hr_buf = buffer_count == 1
                ? sample->GetBufferByIndex(0, &buffer)
                : sample->ConvertToContiguousBuffer(&buffer);
        bool copied = false;
        if (SUCCEEDED(hr_buf) && buffer) {
            const UINT32 dst_stride = width_ * 4;
            const UINT32 x_byte_off = crop_x_ * 4;
            IMF2DBuffer* buf2d = nullptr;
            if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(&buf2d))) && buf2d) {
                BYTE* scanline0 = nullptr;
                LONG pitch = 0;
                if (SUCCEEDED(buf2d->Lock2D(&scanline0, &pitch)) && scanline0) {
                    const UINT32 copy_bytes = std::min<UINT32>(dst_stride,
                        pitch >= 0 ? UINT32(pitch) : UINT32(-pitch));
                    for (UINT32 y = 0; y < height_; ++y) {
                        const BYTE* src_row = scanline0 +
                            static_cast<LONGLONG>(crop_y_ + y) * pitch + x_byte_off;
                        std::memcpy(pixels_.data() + static_cast<size_t>(y) * dst_stride,
                                    src_row, copy_bytes);
                    }
                    buf2d->Unlock2D();
                    copied = true;
                }
                safe_release(buf2d);
            } else {
                BYTE* data = nullptr;
                DWORD cur_len = 0;
                if (SUCCEEDED(buffer->Lock(&data, nullptr, &cur_len)) && data && raw_height_ > 0) {
                    LONG src_stride = default_stride_ ? default_stride_ : static_cast<LONG>(raw_width_ * 4);
                    UINT32 abs_stride = static_cast<UINT32>(src_stride < 0 ? -src_stride : src_stride);
                    const UINT32 min_stride = (crop_x_ + width_) * 4;
                    if (cur_len / raw_height_ > abs_stride &&
                        (cur_len % raw_height_) == 0) {
                        abs_stride = cur_len / raw_height_;
                    }
                    if (abs_stride >= min_stride &&
                        static_cast<UINT64>(abs_stride) * (crop_y_ + height_) <= cur_len) {
                        for (UINT32 y = 0; y < height_; ++y) {
                            const UINT32 raw_y = src_stride < 0 ? (raw_height_ - 1 - (crop_y_ + y)) : (crop_y_ + y);
                            const BYTE* src_row = data + static_cast<size_t>(raw_y) * abs_stride + x_byte_off;
                            std::memcpy(pixels_.data() + static_cast<size_t>(y) * dst_stride,
                                        src_row, dst_stride);
                        }
                        copied = true;
                    }
                    buffer->Unlock();
                }
            }
            safe_release(buffer);
        }
        safe_release(sample);
        if (copied) return true;
    }
    return false;
}
} // namespace sailframe::ui
