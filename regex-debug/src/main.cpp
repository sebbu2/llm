#include <SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>

#include <string>
#include <vector>
#include <cstdio>
#include <cstring>
#include <algorithm>

#include "RegexEngineCatalog.hpp"
#include "RegexPolicyGuard.hpp"
#include "InstrumentedNfaTracer.hpp"
#include "ColorTheme.hpp"

// Helper to draw colored highlight rectangles over a text area given character offsets
static void renderSpanOverlay(
    ImDrawList* drawList,
    ImVec2 textOrigin,
    const std::string& text,
    size_t startByte,
    size_t endByte,
    ImU32 fillCol)
{
    if (startByte >= text.size() || endByte <= startByte) return;
    startByte = std::min(startByte, text.size());
    endByte = std::min(endByte, text.size());

    size_t cur = startByte;
    while (cur < endByte) {
        size_t lineStart = text.rfind('\n', cur);
        lineStart = (lineStart == std::string::npos) ? 0 : lineStart + 1;

        size_t lineEnd = text.find('\n', cur);
        if (lineEnd == std::string::npos) lineEnd = text.size();

        size_t segEnd = std::min(endByte, lineEnd);

        int lineIdx = 0;
        for (size_t i = 0; i < lineStart; ++i) {
            if (text[i] == '\n') ++lineIdx;
        }

        float lineH = ImGui::GetTextLineHeightWithSpacing();
        float y0 = textOrigin.y + lineIdx * lineH;
        float y1 = y0 + ImGui::GetTextLineHeight();

        ImVec2 p0(textOrigin.x + ImGui::CalcTextSize(text.c_str() + lineStart, text.c_str() + cur).x, y0);
        ImVec2 p1(textOrigin.x + ImGui::CalcTextSize(text.c_str() + lineStart, text.c_str() + segEnd).x, y1);

        if (p1.x <= p0.x) p1.x = p0.x + 6.0f;
        drawList->AddRectFilled(p0, p1, fillCol, 3.0f);

        cur = (segEnd < endByte && segEnd < text.size() && text[segEnd] == '\n') ? segEnd + 1 : segEnd;
    }
}

// Wraps an item onto the next line if its estimated width exceeds remaining horizontal space
static void wrapIfNeeded(float neededWidth, bool& atLineStart) {
    float avail = ImGui::GetContentRegionAvail().x;
    if (!atLineStart && neededWidth > avail) {
        ImGui::NewLine();
        atLineStart = true;
    }
}

int main(int argc, char* argv[]) {
    (void)argc; (void)argv;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return 1;

    SDL_Window* window = SDL_CreateWindow(
        "Regex Coach — Offline Multi-Engine NFA Debugger",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1280, 720,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    if (!window) {
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) {
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();

    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer2_Init(renderer);

    const auto& flavors = getAllFlavors();
    int flavorIdx = 0; // PCRE2 default
    uint32_t activeModifiers = MOD_GLOBAL;
    bool stepThroughAllData = false;

    PolicySettings policy;
    HighlightPalette palette;

    char patternBuf[4096] = R"((https?)://([a-z0-9.-]+)(?::(\d+))?(/[^\s]*)?)";
    char subjectBuf[8192] =
        "Primary: https://example.org:8443/v2/items\n"
        "Fallback: http://localhost/test?debug=1";

    TraceResult traceRes;
    std::vector<PolicyFinding> policyFindings;
    bool policyBlocked = false;
    int stepCursor = 0;
    bool dirty = true;

    auto recompute = [&]() {
        const FlavorSpec& spec = flavors[flavorIdx];
        std::string pat(patternBuf);
        std::string subj(subjectBuf);

        policyFindings = RegexPolicyGuard::evaluate(pat, spec, policy, policyBlocked);
        if (policyBlocked) {
            traceRes = TraceResult{};
            stepCursor = 0;
            dirty = false;
            return;
        }

        traceRes = InstrumentedNfaTracer::trace(
            pat, subj, spec, activeModifiers, policy.maxTraceSteps, stepThroughAllData);
        stepCursor = 0;
        dirty = false;
    };

    bool running = true;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL2_ProcessEvent(&event);
            if (event.type == SDL_QUIT) running = false;
            if (event.type == SDL_WINDOWEVENT &&
                event.window.event == SDL_WINDOWEVENT_CLOSE &&
                event.window.windowID == SDL_GetWindowID(window)) {
                running = false;
            }
        }

        if (dirty) recompute();

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        ImGuiWindowFlags mainFlags =
            ImGuiWindowFlags_NoDecoration |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_HorizontalScrollbar;

        ImGui::Begin("RegexCoachMain", nullptr, mainFlags);

        const ImGuiStyle& style = ImGui::GetStyle();
        const float minFieldWidth = 320.0f;
        const float minPatternHeight = 84.0f;
        const float minSubjectHeight = 140.0f;

        // Top bar: Engine selector, color toggle, step-all-data toggle, and wrapped modifiers
        const FlavorSpec& curFlavor = flavors[flavorIdx];
        bool atLineStart = true;

        float comboW = 240.0f + ImGui::CalcTextSize("Engine").x + style.ItemInnerSpacing.x;
        wrapIfNeeded(comboW, atLineStart);
        ImGui::SetNextItemWidth(240.0f);
        if (ImGui::BeginCombo("Engine", curFlavor.displayName)) {
            for (int i = 0; i < static_cast<int>(flavors.size()); ++i) {
                bool selected = (i == flavorIdx);
                if (ImGui::Selectable(flavors[i].displayName, selected)) {
                    flavorIdx = i;
                    dirty = true;
                }
                if (selected) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        atLineStart = false;

        const char* colorLabel = "Colorize Regex & Output";
        float colorW = ImGui::CalcTextSize(colorLabel).x + ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + style.ItemSpacing.x;
        wrapIfNeeded(colorW, atLineStart);
        ImGui::SameLine();
        ImGui::Checkbox(colorLabel, &palette.colorizeEnabled);
        atLineStart = false;

        const char* allDataLabel = "Step through all data";
        float allDataW = ImGui::CalcTextSize(allDataLabel).x + ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + style.ItemSpacing.x;
        wrapIfNeeded(allDataW, atLineStart);
        ImGui::SameLine();
        if (ImGui::Checkbox(allDataLabel, &stepThroughAllData)) {
            dirty = true;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Trace across all subject offsets and attempts rather than stopping/skipping to matches");
        }
        atLineStart = false;

        for (const auto& m : curFlavor.modifiers) {
            char label[64];
            std::snprintf(label, sizeof(label), "%c (%s)", m.flag, m.name);
            float modW = ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + style.ItemSpacing.x;
            wrapIfNeeded(modW, atLineStart);
            ImGui::SameLine();

            bool enabled = (activeModifiers & m.bit) != 0;
            if (ImGui::Checkbox(label, &enabled)) {
                if (enabled) activeModifiers |= m.bit;
                else activeModifiers &= ~m.bit;
                dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", m.description);
            atLineStart = false;
        }
        if (!atLineStart) ImGui::NewLine();

        // Policy Guard controls (auto-wrapping)
        if (ImGui::CollapsingHeader("Feature Policy Guard (Lookaround, Recursion, Backrefs, Nested Quantifiers)")) {
            const char* actions[] = {"Allow", "Warn", "Disable"};
            bool polLineStart = true;

            auto policyCombo = [&](const char* id, PolicyAction& val) {
                float w = 110.0f + ImGui::CalcTextSize(id).x + style.ItemInnerSpacing.x + style.ItemSpacing.x;
                wrapIfNeeded(w, polLineStart);
                if (!polLineStart) ImGui::SameLine();
                int v = static_cast<int>(val);
                ImGui::SetNextItemWidth(110.0f);
                if (ImGui::Combo(id, &v, actions, IM_ARRAYSIZE(actions))) {
                    val = static_cast<PolicyAction>(v);
                    dirty = true;
                }
                polLineStart = false;
            };

            policyCombo("Lookahead", policy.lookahead);
            policyCombo("Lookbehind", policy.lookbehind);
            policyCombo("Recursion", policy.recursion);
            policyCombo("Backrefs", policy.backreference);
            policyCombo("Nested Quant.", policy.nestedQuantifier);

            float maxStepsW = 120.0f + ImGui::CalcTextSize("Max Steps").x + style.ItemInnerSpacing.x + style.ItemSpacing.x;
            wrapIfNeeded(maxStepsW, polLineStart);
            if (!polLineStart) ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::InputScalar("Max Steps", ImGuiDataType_U32, &policy.maxTraceSteps)) {
                dirty = true;
            }
            ImGui::NewLine();
        }

        const TraceFrame* curFrame = nullptr;
        if (!traceRes.frames.empty()) {
            stepCursor = std::clamp(stepCursor, 0, static_cast<int>(traceRes.frames.size()) - 1);
            curFrame = &traceRes.frames[stepCursor];
        }

        float inputWidth = std::max(minFieldWidth, ImGui::GetContentRegionAvail().x);
        float availH = ImGui::GetContentRegionAvail().y;
        float patternHeight = std::max(minPatternHeight, availH * 0.14f);
        float subjectHeight = std::max(minSubjectHeight, availH * 0.24f);

        // Pattern editor with minimum size and live token highlight
        ImGui::Text("Regular Expression Pattern:");
        ImVec2 patPos = ImGui::GetCursorScreenPos();
        if (ImGui::InputTextMultiline("##Pattern", patternBuf, sizeof(patternBuf),
                                      ImVec2(inputWidth, patternHeight),
                                      ImGuiInputTextFlags_AllowTabInput)) {
            dirty = true;
        }
        if (palette.colorizeEnabled && curFrame) {
            renderSpanOverlay(ImGui::GetWindowDrawList(),
                              ImVec2(patPos.x + style.FramePadding.x,
                                     patPos.y + style.FramePadding.y),
                              patternBuf, curFrame->patOffset, curFrame->patOffset + curFrame->patLength,
                              palette.activeStepTokenBg);
        }

        // Subject / Output editor with minimum size and match & group coloring
        ImGui::Text("Target Text & Output Matches:");
        ImVec2 subPos = ImGui::GetCursorScreenPos();
        if (ImGui::InputTextMultiline("##Subject", subjectBuf, sizeof(subjectBuf),
                                      ImVec2(inputWidth, subjectHeight),
                                      ImGuiInputTextFlags_AllowTabInput)) {
            dirty = true;
        }
        if (palette.colorizeEnabled) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 innerOrigin(subPos.x + style.FramePadding.x,
                               subPos.y + style.FramePadding.y);

            for (const auto& m : traceRes.matches) {
                renderSpanOverlay(dl, innerOrigin, subjectBuf, m.start, m.end, palette.groupColors[0]);
            }
            if (curFrame) {
                ImU32 stepCol = curFrame->isBacktrack ? palette.backtrackSpanBg : palette.matchSpanBg;
                renderSpanOverlay(dl, innerOrigin, subjectBuf, curFrame->subjStart, curFrame->subjPos, stepCol);

                for (size_t g = 1; g < curFrame->captures.size(); ++g) {
                    auto [gs, ge] = curFrame->captures[g];
                    if (gs != std::string::npos && ge != std::string::npos && ge > gs) {
                        renderSpanOverlay(dl, innerOrigin, subjectBuf, gs, ge, palette.groupColors[g % 6]);
                    }
                }
            }
        }

        // Step transport controls (auto-wrapping)
        ImGui::Separator();
        bool stepLineStart = true;
        auto addStepBtn = [&](const char* label, auto&& onClick) {
            float btnW = ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
            wrapIfNeeded(btnW, stepLineStart);
            if (!stepLineStart) ImGui::SameLine();
            if (ImGui::Button(label)) {
                onClick();
            }
            stepLineStart = false;
        };

        addStepBtn("|< Reset", [&]() { stepCursor = 0; });
        addStepBtn("< Step Back", [&]() { stepCursor = std::max(0, stepCursor - 1); });
        addStepBtn("Step Forward >", [&]() {
            stepCursor = std::min(std::max(0, static_cast<int>(traceRes.frames.size()) - 1), stepCursor + 1);
        });
        addStepBtn("Next Backtrack >>", [&]() {
            for (int i = stepCursor + 1; i < static_cast<int>(traceRes.frames.size()); ++i) {
                if (traceRes.frames[i].isBacktrack) { stepCursor = i; break; }
            }
        });
        addStepBtn(">| End", [&]() {
            stepCursor = std::max(0, static_cast<int>(traceRes.frames.size()) - 1);
        });

        int maxIdx = std::max(0, static_cast<int>(traceRes.frames.size()) - 1);
        float sliderW = std::clamp(ImGui::GetContentRegionAvail().x * 0.25f, 160.0f, 320.0f);
        float sliderTotalW = sliderW + ImGui::CalcTextSize("Step").x + style.ItemInnerSpacing.x + style.ItemSpacing.x;
        wrapIfNeeded(sliderTotalW, stepLineStart);
        if (!stepLineStart) ImGui::SameLine();
        ImGui::SetNextItemWidth(sliderW);
        ImGui::SliderInt("Step", &stepCursor, 0, maxIdx);
        stepLineStart = false;

        wrapIfNeeded(180.0f, stepLineStart);
        if (!stepLineStart) ImGui::SameLine();
        if (!traceRes.error.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "Error: %s", traceRes.error.c_str());
        } else if (curFrame) {
            ImGui::Text("Step %u/%zu | Pos %zu | %s%s%s",
                        curFrame->step + 1, traceRes.frames.size(), curFrame->subjPos,
                        curFrame->actionDesc.c_str(),
                        curFrame->isBacktrack ? " [BACKTRACK]" : "",
                        traceRes.truncated ? " [TRUNCATED]" : "");
        } else if (policyBlocked) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "BLOCKED by Policy Guard");
        } else {
            ImGui::Text("0 steps");
        }
        ImGui::NewLine();

        // Bottom scrollable detail area with Matched spans & Policy diagnostics
        float bottomH = std::max(140.0f, ImGui::GetContentRegionAvail().y);
        if (ImGui::BeginChild("BottomScrollArea", ImVec2(0.0f, bottomH), false,
                              ImGuiWindowFlags_HorizontalScrollbar)) {
            float colMinW = 340.0f;
            float totalAvailW = std::max(colMinW * 2.0f, ImGui::GetContentRegionAvail().x);
            int numCols = (totalAvailW >= colMinW * 2.0f) ? 2 : 1;

            ImGui::Columns(numCols, "BottomSplit", true);
            ImGui::Text("Matches (%zu):", traceRes.matches.size());
            if (ImGui::BeginTable("MatchesTbl", 3,
                                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX)) {
                ImGui::TableSetupColumn("#");
                ImGui::TableSetupColumn("Span");
                ImGui::TableSetupColumn("Matched Text");
                ImGui::TableHeadersRow();
                std::string subjStr(subjectBuf);
                for (size_t i = 0; i < traceRes.matches.size(); ++i) {
                    const auto& m = traceRes.matches[i];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::Text("%zu", i + 1);
                    ImGui::TableSetColumnIndex(1); ImGui::Text("[%zu..%zu)", m.start, m.end);
                    ImGui::TableSetColumnIndex(2);
                    if (m.end <= subjStr.size() && m.end >= m.start) {
                        ImGui::TextUnformatted(subjStr.substr(m.start, m.end - m.start).c_str());
                    }
                }
                ImGui::EndTable();
            }

            if (numCols == 2) {
                ImGui::NextColumn();
            } else {
                ImGui::Spacing();
            }

            ImGui::Text("Policy Guard Findings (%zu):", policyFindings.size());
            if (ImGui::BeginTable("PolicyTbl", 3,
                                ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX)) {
                ImGui::TableSetupColumn("Action");
                ImGui::TableSetupColumn("Feature");
                ImGui::TableSetupColumn("Details");
                ImGui::TableHeadersRow();
                for (const auto& f : policyFindings) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(f.action == PolicyAction::Disable ? "DISABLED" : "WARN");
                    ImGui::TableSetColumnIndex(1);
                    ImGui::TextUnformatted(f.category.c_str());
                    ImGui::TableSetColumnIndex(2);
                    ImGui::TextUnformatted(f.detail.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::Columns(1);
        }
        ImGui::EndChild();

        ImGui::End();

        ImGui::Render();
        SDL_RenderSetScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer, 24, 26, 30, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
