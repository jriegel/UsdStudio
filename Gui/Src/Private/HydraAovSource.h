#ifndef USDSTUDIO_HYDRAAOVSOURCE_H
#define USDSTUDIO_HYDRAAOVSOURCE_H

#include <memory>
#include <cstdint>
#include <vector>

#include "pxr/pxr.h"

class QRhi;
class QRhiTexture;
class QRhiResourceUpdateBatch;

PXR_NAMESPACE_OPEN_SCOPE
class HdRenderBuffer;
PXR_NAMESPACE_CLOSE_SCOPE

PXR_NAMESPACE_USING_DIRECTIVE

// How a rendered Hydra color AOV gets into a QRhiTexture the viewport can
// sample. CpuAovSource (Map + convert + upload) works for every delegate;
// a future VulkanAovSource would import Hgi's VkImage zero-copy.
class HydraAovSource
{
public:
    virtual ~HydraAovSource();

    // Converts rb's mapped samples into an RGBA16F upload of size
    // width x height and schedules the texture upload. Resolves rb first: a
    // multi-sampled AOV (hdEmbree's color buffer) only holds the averaged image
    // in Map()'s buffer after Resolve() has folded the sample buffer into it.
    // Returns false if the buffer is unusable (unmapped, unsupported format,
    // size mismatch).
    virtual bool present(HdRenderBuffer* rb, QRhiTexture* tex,
                         int width, int height,
                         QRhiResourceUpdateBatch* updates) = 0;
};

// The Qt-free half of CpuAovSource::present(): resolve rb, map it and copy it
// into rgba as width x height RGBA halfs (alpha filled in when the AOV has
// three channels). Split out so the exact bytes the viewport uploads can be
// checked without a QRhi device. Returns false if rb is unmapped, its size
// disagrees with width x height, or its format is not a color format.
bool AovFillRgba16F(HdRenderBuffer* rb, int width, int height,
                    std::vector<uint16_t>& rgba);

std::unique_ptr<HydraAovSource> MakeCpuAovSource();

#endif // USDSTUDIO_HYDRAAOVSOURCE_H
