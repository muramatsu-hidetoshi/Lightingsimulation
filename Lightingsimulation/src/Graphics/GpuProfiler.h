#pragma once

#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <string>
#include <vector>

struct GpuPassTiming {
    std::string name;
    float       ms = 0.0f;
};

/// D3D11 Timestamp Query (3フレーム遅延非同期回収) によるパス別 GPU 時間計測器。
class GpuProfiler {
public:
    static constexpr size_t kFrameLatency = 3;
    static constexpr size_t kMaxPasses    = 16;

    bool Initialize(ID3D11Device* device) {
        if (!device) {
            return false;
        }
        D3D11_QUERY_DESC disjointDesc{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
        D3D11_QUERY_DESC tsDesc{ D3D11_QUERY_TIMESTAMP, 0 };

        for (size_t f = 0; f < kFrameLatency; ++f) {
            FrameQueries& fq = m_frames[f];
            if (FAILED(device->CreateQuery(&disjointDesc, &fq.disjoint)) ||
                FAILED(device->CreateQuery(&tsDesc, &fq.frameBegin)) ||
                FAILED(device->CreateQuery(&tsDesc, &fq.frameEnd))) {
                return false;
            }
            for (size_t p = 0; p < kMaxPasses; ++p) {
                if (FAILED(device->CreateQuery(&tsDesc, &fq.passes[p].begin)) ||
                    FAILED(device->CreateQuery(&tsDesc, &fq.passes[p].end))) {
                    return false;
                }
            }
        }
        m_initialized = true;
        return true;
    }

    void BeginFrame(ID3D11DeviceContext* context) {
        if (!m_initialized || !context) {
            return;
        }

        // 2フレーム前の結果を非同期回収 (CPUストールなし)
        if (m_frameCount >= kFrameLatency) {
            const size_t readIdx = m_frameCount % kFrameLatency;
            CollectFrameResults(context, m_frames[readIdx]);
        }

        FrameQueries& cur = m_frames[m_frameCount % kFrameLatency];
        cur.passCount = 0;
        context->Begin(cur.disjoint.Get());
        context->End(cur.frameBegin.Get());
    }

    void BeginPass(ID3D11DeviceContext* context, const char* name) {
        if (!m_initialized || !context) {
            return;
        }
        FrameQueries& cur = m_frames[m_frameCount % kFrameLatency];
        if (cur.passCount >= kMaxPasses) {
            return;
        }
        PassQueries& pq = cur.passes[cur.passCount];
        pq.name = name ? name : "Pass";
        context->End(pq.begin.Get());
    }

    void EndPass(ID3D11DeviceContext* context) {
        if (!m_initialized || !context) {
            return;
        }
        FrameQueries& cur = m_frames[m_frameCount % kFrameLatency];
        if (cur.passCount >= kMaxPasses) {
            return;
        }
        context->End(cur.passes[cur.passCount].end.Get());
        ++cur.passCount;
    }

    void EndFrame(ID3D11DeviceContext* context) {
        if (!m_initialized || !context) {
            return;
        }
        FrameQueries& cur = m_frames[m_frameCount % kFrameLatency];
        context->End(cur.frameEnd.Get());
        context->End(cur.disjoint.Get());
        ++m_frameCount;
    }

    const std::vector<GpuPassTiming>& GetResults() const { return m_results; }
    float GetTotalGpuMs() const { return m_totalGpuMs; }

private:
    struct PassQueries {
        std::string                        name;
        Microsoft::WRL::ComPtr<ID3D11Query> begin;
        Microsoft::WRL::ComPtr<ID3D11Query> end;
    };

    struct FrameQueries {
        Microsoft::WRL::ComPtr<ID3D11Query>     disjoint;
        Microsoft::WRL::ComPtr<ID3D11Query>     frameBegin;
        Microsoft::WRL::ComPtr<ID3D11Query>     frameEnd;
        std::array<PassQueries, kMaxPasses>     passes{};
        size_t                                  passCount = 0;
    };

    void CollectFrameResults(ID3D11DeviceContext* context, const FrameQueries& fq) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjointData{};
        if (context->GetData(fq.disjoint.Get(), &disjointData, sizeof(disjointData), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
            return;
        }
        if (disjointData.Disjoint || disjointData.Frequency == 0) {
            return;
        }

        const double freqMs = static_cast<double>(disjointData.Frequency) / 1000.0;
        UINT64 fBegin = 0, fEnd = 0;
        if (context->GetData(fq.frameBegin.Get(), &fBegin, sizeof(fBegin), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
            context->GetData(fq.frameEnd.Get(), &fEnd, sizeof(fEnd), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
            fEnd >= fBegin) {
            const float rawTotal = static_cast<float>(static_cast<double>(fEnd - fBegin) / freqMs);
            m_totalGpuMs = (m_totalGpuMs <= 0.0f) ? rawTotal : (m_totalGpuMs * 0.85f + rawTotal * 0.15f);
        }

        if (m_results.size() != fq.passCount) {
            m_results.resize(fq.passCount);
        }
        for (size_t i = 0; i < fq.passCount; ++i) {
            UINT64 pBegin = 0, pEnd = 0;
            if (context->GetData(fq.passes[i].begin.Get(), &pBegin, sizeof(pBegin), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                context->GetData(fq.passes[i].end.Get(), &pEnd, sizeof(pEnd), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                pEnd >= pBegin) {
                const float rawMs = static_cast<float>(static_cast<double>(pEnd - pBegin) / freqMs);
                const float prev  = (m_results[i].name == fq.passes[i].name) ? m_results[i].ms : rawMs;
                m_results[i].name = fq.passes[i].name;
                m_results[i].ms   = prev * 0.85f + rawMs * 0.15f;
            }
        }
    }

    std::array<FrameQueries, kFrameLatency> m_frames{};
    std::vector<GpuPassTiming>              m_results;
    float                                   m_totalGpuMs  = 0.0f;
    size_t                                  m_frameCount  = 0;
    bool                                    m_initialized = false;
};
