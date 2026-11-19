#pragma once

struct RenderContext;

/// レンダリングパイプラインを構成する各パスの基底インターフェース。
class RenderPass {
public:
    bool enabled = true;

    virtual ~RenderPass() = default;
    virtual const char* GetName() const = 0;
    virtual void        Execute(RenderContext& ctx) = 0;
};
