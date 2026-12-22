// A test-only decoder, staged exclusively under the test runner.
#include "v233_decoder.h"
#include <cstring>

static int32_t Probe(const uint8_t* data, size_t size) {
    return size >= 8 && !std::memcmp(data, "V233TEST", 8) ? 100 : 0;
}

static v233_status Decode(const v233_request* req, v233_result* out) {
    if (req->head_size < req->file_size) return V233_ERR_NEED_MORE;
    if (req->target_longest > 256 || req->head[req->head_size - 1] != '!') return V233_ERR_FORMAT;
    auto* px = static_cast<uint8_t*>(req->alloc(req->alloc_user, 100 * 100 * 4));
    if (!px) return V233_ERR_OOM;
    std::memset(px, 255, 100 * 100 * 4);
    out->image = {100, 100, 400, px};
    std::memcpy(out->format, "SVG", 4);
    return V233_OK;
}

extern "C" __declspec(dllexport) const v233_decoder_v1* v233_decoder_entry() {
    static const v233_decoder_v1 api{
        V233_DECODER_ABI, sizeof(v233_decoder_v1), "retry", "Retry", "retry", Probe, Decode};
    return &api;
}
