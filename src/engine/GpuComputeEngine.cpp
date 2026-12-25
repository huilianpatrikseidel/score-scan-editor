#include "engine/GpuComputeEngine.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <sstream>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <d3d11.h>
#  include <d3dcompiler.h>
#  include <dxgi.h>
#endif

namespace sss {
namespace {

std::mutex g_stateMutex;
std::string g_preferredId = "auto";
std::string g_activeName = "CPU (Multithreaded)";

#if defined(_WIN32)

// Minimal portable COM smart pointer (avoids <wrl/client.h> dependency on MinGW Clang).
template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& o) noexcept : m_ptr(o.m_ptr) { o.m_ptr = nullptr; }
    ComPtr& operator=(ComPtr&& o) noexcept {
        if (this != &o) { reset(); m_ptr = o.m_ptr; o.m_ptr = nullptr; }
        return *this;
    }
    void reset() noexcept {
        if (m_ptr) { m_ptr->Release(); m_ptr = nullptr; }
    }
    T* get() const noexcept { return m_ptr; }
    T* operator->() const noexcept { return m_ptr; }
    explicit operator bool() const noexcept { return m_ptr != nullptr; }
    T** put() noexcept { reset(); return &m_ptr; }
private:
    T* m_ptr{nullptr};
};

std::string wideToUtf8(const wchar_t* ws) {
    if (!ws || ws[0] == L'\0') return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::string makeLuidId(const LUID& luid) {
    std::ostringstream os;
    os << "luid:" << static_cast<uint32_t>(luid.HighPart) << ":" << static_cast<uint32_t>(luid.LowPart);
    return os.str();
}

const char* kDewarpHlsl = R"(
cbuffer DewarpParams : register(b0) {
    uint g_srcW;
    uint g_srcH;
    uint g_dstW;
    uint g_dstH;
};

Texture2D<float> g_srcTex : register(t0);
StructuredBuffer<float2> g_colTop : register(t1);
StructuredBuffer<float2> g_colBot : register(t2);
StructuredBuffer<float>  g_colUe  : register(t3);
StructuredBuffer<float>  g_rowV   : register(t4);
StructuredBuffer<float2> g_rowDL  : register(t5);
StructuredBuffer<float2> g_rowDR  : register(t6);

RWTexture2D<unorm float> g_dstTex : register(u0);

float cubicWeight(float x) {
    const float a = -0.5;
    x = abs(x);
    if (x <= 1.0) return (a + 2.0) * x * x * x - (a + 3.0) * x * x + 1.0;
    if (x < 2.0)  return a * x * x * x - 5.0 * a * x * x + 8.0 * a * x - 4.0 * a;
    return 0.0;
}

float sampleSrc(int x, int y) {
    x = clamp(x, 0, (int)g_srcW - 1);
    y = clamp(y, 0, (int)g_srcH - 1);
    return g_srcTex.Load(int3(x, y, 0)) * 255.0;
}

[numthreads(16, 16, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    if (tid.x >= g_dstW || tid.y >= g_dstH) return;

    float2 pt = g_colTop[tid.x];
    float2 pb = g_colBot[tid.x];
    float  ue = g_colUe[tid.x];
    float  vf = g_rowV[tid.y];
    float2 dl = g_rowDL[tid.y];
    float2 dr = g_rowDR[tid.y];

    float omv = 1.0 - vf;
    float omue = 1.0 - ue;
    float px = omv * pt.x + vf * pb.x + omue * dl.x + ue * dr.x;
    float py = omv * pt.y + vf * pb.y + omue * dl.y + ue * dr.y;

    float sx = px * (float)(g_srcW - 1);
    float sy = py * (float)(g_srcH - 1);

    if (sx < 0.0 || sy < 0.0 || sx > (float)(g_srcW - 1) || sy > (float)(g_srcH - 1)) {
        g_dstTex[tid.xy] = 1.0;
        return;
    }

    int ix = (int)floor(sx);
    int iy = (int)floor(sy);
    float fx = sx - (float)ix;
    float fy = sy - (float)iy;

    float wx[4];
    float wy[4];
    [unroll] for (int k = -1; k <= 2; ++k) {
        wx[k + 1] = cubicWeight((float)k - fx);
        wy[k + 1] = cubicWeight((float)k - fy);
    }

    float acc = 0.0;
    [unroll] for (int dy = -1; dy <= 2; ++dy) {
        float rowSum = 0.0;
        [unroll] for (int dx = -1; dx <= 2; ++dx) {
            rowSum += sampleSrc(ix + dx, iy + dy) * wx[dx + 1];
        }
        acc += rowSum * wy[dy + 1];
    }

    g_dstTex[tid.xy] = clamp(acc, 0.0, 255.0) / 255.0;
}
)";

struct alignas(16) DewarpCBuffer {
    uint32_t srcW{0};
    uint32_t srcH{0};
    uint32_t dstW{0};
    uint32_t dstH{0};
};

struct D3D11Context {
    std::string adapterId;
    std::string adapterName;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Buffer> cbuffer;
    bool failed{false};

    void release() {
        cbuffer.reset();
        shader.reset();
        ctx.reset();
        device.reset();
        adapterId.clear();
        adapterName.clear();
        failed = false;
    }
};

D3D11Context g_d3d;

std::vector<GpuAdapterInfo> enumAdaptersWin32() {
    std::vector<GpuAdapterInfo> out;
    out.push_back({"auto", "Auto (Best GPU)", 0, false, false});

    std::vector<GpuAdapterInfo> gpus;
    ComPtr<IDXGIFactory1> factory;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.put())))) {
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> adapter;
            if (FAILED(factory->EnumAdapters1(i, adapter.put()))) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(adapter->GetDesc1(&desc))) continue;
            if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) continue;
            GpuAdapterInfo info;
            info.id = makeLuidId(desc.AdapterLuid);
            info.name = wideToUtf8(desc.Description);
            info.dedicated_vram_mb = static_cast<uint64_t>(desc.DedicatedVideoMemory / (1024ULL * 1024ULL));
            info.is_software = false;
            info.is_cpu_fallback = false;
            gpus.push_back(std::move(info));
        }
    }

    std::sort(gpus.begin(), gpus.end(), [](const GpuAdapterInfo& a, const GpuAdapterInfo& b) {
        return a.dedicated_vram_mb > b.dedicated_vram_mb;
    });
    for (auto& g : gpus) out.push_back(std::move(g));
    out.push_back({"cpu", "CPU Only (Multithreaded)", 0, false, true});
    return out;
}

bool ensureD3D11DeviceLocked(const std::string& prefId) {
    if (prefId == "cpu") {
        g_d3d.release();
        g_activeName = "CPU (Multithreaded)";
        return false;
    }

    if (g_d3d.device && g_d3d.shader && g_d3d.cbuffer && g_d3d.adapterId == prefId) {
        return true;
    }
    if (g_d3d.failed && g_d3d.adapterId == prefId) {
        return false;
    }

    g_d3d.release();
    g_d3d.adapterId = prefId;

    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(factory.put())))) {
        g_d3d.failed = true;
        g_activeName = "CPU (Multithreaded)";
        return false;
    }

    ComPtr<IDXGIAdapter1> chosen;
    std::string chosenName;
    uint64_t bestVram = 0;
    for (UINT i = 0;; ++i) {
        ComPtr<IDXGIAdapter1> cand;
        if (FAILED(factory->EnumAdapters1(i, cand.put()))) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(cand->GetDesc1(&desc))) continue;
        if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) continue;

        const std::string cid = makeLuidId(desc.AdapterLuid);
        const uint64_t vram = static_cast<uint64_t>(desc.DedicatedVideoMemory);
        if (prefId == "auto") {
            if (!chosen || vram > bestVram) {
                chosen = std::move(cand);
                bestVram = vram;
                chosenName = wideToUtf8(desc.Description);
            }
        } else if (cid == prefId) {
            chosen = std::move(cand);
            chosenName = wideToUtf8(desc.Description);
            break;
        }
    }

    // If preferred LUID no longer exists, fall back to best hardware GPU.
    if (!chosen && prefId != "auto") {
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIAdapter1> cand;
            if (FAILED(factory->EnumAdapters1(i, cand.put()))) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (FAILED(cand->GetDesc1(&desc))) continue;
            if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0) continue;
            const uint64_t vram = static_cast<uint64_t>(desc.DedicatedVideoMemory);
            if (!chosen || vram > bestVram) {
                chosen = std::move(cand);
                bestVram = vram;
                chosenName = wideToUtf8(desc.Description);
            }
        }
    }

    if (!chosen) {
        g_d3d.failed = true;
        g_activeName = "CPU (Multithreaded)";
        return false;
    }

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL createdLevel = D3D_FEATURE_LEVEL_11_0;
    const HRESULT hrDev = D3D11CreateDevice(
        chosen.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
        D3D11_CREATE_DEVICE_SINGLETHREADED,
        levels, 2, D3D11_SDK_VERSION,
        g_d3d.device.put(), &createdLevel, g_d3d.ctx.put());
    if (FAILED(hrDev) || !g_d3d.device || !g_d3d.ctx) {
        g_d3d.release();
        g_d3d.adapterId = prefId;
        g_d3d.failed = true;
        g_activeName = "CPU (Multithreaded)";
        return false;
    }

    ComPtr<ID3DBlob> csBlob;
    ComPtr<ID3DBlob> errBlob;
    const HRESULT hrComp = D3DCompile(
        kDewarpHlsl, std::strlen(kDewarpHlsl), "dewarp_coons.hlsl",
        nullptr, nullptr, "main", "cs_5_0",
        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
        csBlob.put(), errBlob.put());
    if (FAILED(hrComp) || !csBlob) {
        g_d3d.release();
        g_d3d.adapterId = prefId;
        g_d3d.failed = true;
        g_activeName = "CPU (Multithreaded)";
        return false;
    }

    if (FAILED(g_d3d.device->CreateComputeShader(
            csBlob->GetBufferPointer(), csBlob->GetBufferSize(),
            nullptr, g_d3d.shader.put()))) {
        g_d3d.release();
        g_d3d.adapterId = prefId;
        g_d3d.failed = true;
        g_activeName = "CPU (Multithreaded)";
        return false;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(DewarpCBuffer);
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(g_d3d.device->CreateBuffer(&cbDesc, nullptr, g_d3d.cbuffer.put()))) {
        g_d3d.release();
        g_d3d.adapterId = prefId;
        g_d3d.failed = true;
        g_activeName = "CPU (Multithreaded)";
        return false;
    }

    g_d3d.adapterName = chosenName;
    g_activeName = chosenName + " (D3D11)";
    return true;
}

template <typename T>
ComPtr<ID3D11ShaderResourceView> createStructuredSrv(
    ID3D11Device* dev, std::span<const T> data, ComPtr<ID3D11Buffer>& outBuf) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(data.size() * sizeof(T));
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = sizeof(T);
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = data.data();
    if (FAILED(dev->CreateBuffer(&bd, &init, outBuf.put()))) return {};

    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = DXGI_FORMAT_UNKNOWN;
    sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    sd.Buffer.FirstElement = 0;
    sd.Buffer.NumElements = static_cast<UINT>(data.size());
    ComPtr<ID3D11ShaderResourceView> srv;
    if (FAILED(dev->CreateShaderResourceView(outBuf.get(), &sd, srv.put()))) return {};
    return srv;
}

#endif // _WIN32

} // namespace

std::vector<GpuAdapterInfo> enumerateProcessingAdapters() {
#if defined(_WIN32)
    return enumAdaptersWin32();
#else
    return {
        {"auto", "Auto (Best GPU)", 0, false, false},
        {"cpu", "CPU Only (Multithreaded)", 0, false, true}
    };
#endif
}

void setPreferredProcessingGpu(std::string_view adapterId) {
    std::lock_guard<std::mutex> lk(g_stateMutex);
    const std::string next = adapterId.empty() ? std::string("auto") : std::string(adapterId);
    if (next == g_preferredId) return;
    g_preferredId = next;
#if defined(_WIN32)
    g_d3d.failed = false;
    if (g_preferredId == "cpu") {
        g_d3d.release();
        g_activeName = "CPU (Multithreaded)";
    }
#else
    g_activeName = "CPU (Multithreaded)";
#endif
}

std::string preferredProcessingGpu() {
    std::lock_guard<std::mutex> lk(g_stateMutex);
    return g_preferredId;
}

std::string activeProcessingBackendName() {
    std::lock_guard<std::mutex> lk(g_stateMutex);
    return g_activeName;
}

bool tryGpuDewarpCoons(
    const ImageBuffer& graySrc,
    std::span<const Vec2f> colTop,
    std::span<const Vec2f> colBot,
    std::span<const float> colUe,
    std::span<const float> rowV,
    std::span<const Vec2f> rowDeltaL,
    std::span<const Vec2f> rowDeltaR,
    int32_t padL,
    int32_t padT,
    ImageBuffer& outGray) {
#if !defined(_WIN32)
    (void)graySrc; (void)colTop; (void)colBot; (void)colUe;
    (void)rowV; (void)rowDeltaL; (void)rowDeltaR; (void)padL; (void)padT; (void)outGray;
    return false;
#else
    if (graySrc.empty() || graySrc.channels != 1 || outGray.empty() || outGray.channels != 1) return false;
    const uint32_t dstW = static_cast<uint32_t>(colTop.size());
    const uint32_t dstH = static_cast<uint32_t>(rowV.size());
    if (dstW == 0 || dstH == 0) return false;
    if (colBot.size() != dstW || colUe.size() != dstW ||
        rowDeltaL.size() != dstH || rowDeltaR.size() != dstH) return false;
    if (padL < 0 || padT < 0 ||
        padL + static_cast<int32_t>(dstW) > outGray.width ||
        padT + static_cast<int32_t>(dstH) > outGray.height) return false;

    std::lock_guard<std::mutex> lk(g_stateMutex);
    if (!ensureD3D11DeviceLocked(g_preferredId)) return false;

    ID3D11Device* dev = g_d3d.device.get();
    ID3D11DeviceContext* ctx = g_d3d.ctx.get();

    // Source R8_UNORM texture
    D3D11_TEXTURE2D_DESC srcDesc{};
    srcDesc.Width = static_cast<UINT>(graySrc.width);
    srcDesc.Height = static_cast<UINT>(graySrc.height);
    srcDesc.MipLevels = 1;
    srcDesc.ArraySize = 1;
    srcDesc.Format = DXGI_FORMAT_R8_UNORM;
    srcDesc.SampleDesc.Count = 1;
    srcDesc.Usage = D3D11_USAGE_IMMUTABLE;
    srcDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA srcInit{};
    srcInit.pSysMem = graySrc.pixels.data();
    srcInit.SysMemPitch = static_cast<UINT>(graySrc.width);

    ComPtr<ID3D11Texture2D> srcTex;
    if (FAILED(dev->CreateTexture2D(&srcDesc, &srcInit, srcTex.put()))) return false;
    ComPtr<ID3D11ShaderResourceView> srcSrv;
    if (FAILED(dev->CreateShaderResourceView(srcTex.get(), nullptr, srcSrv.put()))) return false;

    // Structured LUT SRVs
    ComPtr<ID3D11Buffer> bTop, bBot, bUe, bV, bDL, bDR;
    auto srvTop = createStructuredSrv(dev, colTop, bTop);
    auto srvBot = createStructuredSrv(dev, colBot, bBot);
    auto srvUe  = createStructuredSrv(dev, colUe, bUe);
    auto srvV   = createStructuredSrv(dev, rowV, bV);
    auto srvDL  = createStructuredSrv(dev, rowDeltaL, bDL);
    auto srvDR  = createStructuredSrv(dev, rowDeltaR, bDR);
    if (!srvTop || !srvBot || !srvUe || !srvV || !srvDL || !srvDR) return false;

    // Destination R8_UNORM UAV texture + staging readback
    D3D11_TEXTURE2D_DESC dstDesc{};
    dstDesc.Width = dstW;
    dstDesc.Height = dstH;
    dstDesc.MipLevels = 1;
    dstDesc.ArraySize = 1;
    dstDesc.Format = DXGI_FORMAT_R8_UNORM;
    dstDesc.SampleDesc.Count = 1;
    dstDesc.Usage = D3D11_USAGE_DEFAULT;
    dstDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;

    ComPtr<ID3D11Texture2D> dstTex;
    if (FAILED(dev->CreateTexture2D(&dstDesc, nullptr, dstTex.put()))) return false;
    ComPtr<ID3D11UnorderedAccessView> dstUav;
    if (FAILED(dev->CreateUnorderedAccessView(dstTex.get(), nullptr, dstUav.put()))) return false;

    D3D11_TEXTURE2D_DESC stageDesc = dstDesc;
    stageDesc.Usage = D3D11_USAGE_STAGING;
    stageDesc.BindFlags = 0;
    stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> stageTex;
    if (FAILED(dev->CreateTexture2D(&stageDesc, nullptr, stageTex.put()))) return false;

    // Update constant buffer
    D3D11_MAPPED_SUBRESOURCE cbMap{};
    if (FAILED(ctx->Map(g_d3d.cbuffer.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &cbMap))) return false;
    auto* cb = static_cast<DewarpCBuffer*>(cbMap.pData);
    cb->srcW = static_cast<uint32_t>(graySrc.width);
    cb->srcH = static_cast<uint32_t>(graySrc.height);
    cb->dstW = dstW;
    cb->dstH = dstH;
    ctx->Unmap(g_d3d.cbuffer.get(), 0);

    // Bind & dispatch
    ID3D11Buffer* cbs[] = {g_d3d.cbuffer.get()};
    ID3D11ShaderResourceView* srvs[] = {
        srcSrv.get(), srvTop.get(), srvBot.get(), srvUe.get(), srvV.get(), srvDL.get(), srvDR.get()
    };
    ID3D11UnorderedAccessView* uavs[] = {dstUav.get()};

    ctx->CSSetShader(g_d3d.shader.get(), nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, cbs);
    ctx->CSSetShaderResources(0, 7, srvs);
    ctx->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);
    ctx->Dispatch((dstW + 15u) / 16u, (dstH + 15u) / 16u, 1u);

    // Unbind
    ID3D11ShaderResourceView* nullSrvs[7] = {};
    ID3D11UnorderedAccessView* nullUavs[1] = {};
    ctx->CSSetShaderResources(0, 7, nullSrvs);
    ctx->CSSetUnorderedAccessViews(0, 1, nullUavs, nullptr);

    // Copy to staging and read back into padded outGray
    ctx->CopyResource(stageTex.get(), dstTex.get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(ctx->Map(stageTex.get(), 0, D3D11_MAP_READ, 0, &map))) return false;

    const auto* srcBytes = static_cast<const uint8_t*>(map.pData);
    for (uint32_t y = 0; y < dstH; ++y) {
        uint8_t* dstRow = outGray.pixels.data() + static_cast<size_t>(static_cast<int32_t>(y) + padT) * outGray.width + padL;
        std::memcpy(dstRow, srcBytes + static_cast<size_t>(y) * map.RowPitch, dstW);
    }
    ctx->Unmap(stageTex.get(), 0);
    return true;
#endif
}

} // namespace sss
