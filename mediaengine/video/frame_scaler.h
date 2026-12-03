#pragma once

#include <d3d11.h>
#include <cstdint>

#include "common/logging/log_meter.h"
#include "common/platform/raii_helpers.h"
#include "scale_kernel.h"

namespace ce::video_scale {

class FrameScaler {
public:
    using PlanBuilder = decltype(&PlanScale);
    explicit FrameScaler(PlanBuilder buildPlan = &PlanScale) : buildPlan_(buildPlan) {}

    struct Request {
        ID3D11ShaderResourceView* source = nullptr;
        uint32_t sourceWidth = 0;
        uint32_t sourceHeight = 0;
        uint32_t outputWidth = 0;
        uint32_t outputHeight = 0;
        KernelSpec kernel;
        uint32_t sourceBits = 8;
        uint32_t outputBits = 8;
        ID3D11RenderTargetView* target = nullptr;
    };

    bool EnsureShaders(ID3D11Device* device);

    bool Scale(ID3D11Device* device, ID3D11DeviceContext* context, const Request& request,
               ID3D11ShaderResourceView** scaled);

    void Reset();

    uint64_t GpuBytes() const;

    const ScalePlan& Plan() const { return plan_; }

private:
    struct PlanKey {
        uint32_t sourceWidth = 0;
        uint32_t sourceHeight = 0;
        uint32_t outputWidth = 0;
        uint32_t outputHeight = 0;
        uint32_t lobes = 0;
        float sideLobeGain = -1.0f;
        IntermediatePrecision precision = IntermediatePrecision::kUnorm16;
        bool ownOutput = false;
        bool operator==(const PlanKey& other) const;
    };
    struct AxisResources {
        ce::ComGuard<ID3D11Buffer> table;
        ce::ComGuard<ID3D11ShaderResourceView> tableView;
        ce::ComGuard<ID3D11Buffer> constants;
    };
    struct Surface {
        ce::ComGuard<ID3D11Texture2D> texture;
        ce::ComGuard<ID3D11RenderTargetView> target;
        ce::ComGuard<ID3D11ShaderResourceView> view;
    };

    bool EnsurePlan(ID3D11Device* device, const Request& request);
    bool CreateAxis(ID3D11Device* device, const AxisTable& table, AxisResources* axis);
    bool CreateSurface(ID3D11Device* device, uint32_t width, uint32_t height, Surface* surface);
    void DrawPass(ID3D11DeviceContext* context, bool horizontal, ID3D11ShaderResourceView* source,
                  ID3D11RenderTargetView* target, uint32_t width, uint32_t height);
    void LogFailure(uint64_t site, const char* what, long hr);

    ID3D11Device* owner_ = nullptr;
    ce::ComGuard<ID3D11VertexShader> vertexShader_;
    ce::ComGuard<ID3D11PixelShader> horizontalShader_;
    ce::ComGuard<ID3D11PixelShader> verticalShader_;

    PlanBuilder buildPlan_;
    PlanKey key_;
    bool planReady_ = false;
    ScalePlan plan_;
    AxisResources horizontal_;
    AxisResources vertical_;
    Surface intermediate_;
    Surface output_;
    ce::log_meter::ChangeGate failureLog_{30000};
};

}
