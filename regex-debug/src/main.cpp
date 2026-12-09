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

// Tracks true horizontal cursor position against the visible content right edge so items wrap reliably.
struct WrapRow {
    float startX = 0.0f;
    float maxRightX = 0.0f;
    float curX = 0.0f;
    bool firstOnLine = true;

    explicit WrapRow(float visibleWidth) {
        const ImGuiStyle& style = ImGui::GetStyle();
        startX = ImGui::GetCursorPosX();
        maxRightX = startX + std::max(120.0f, visibleWidth - style.ScrollbarSize);
        curX = startX;
        firstOnLine = true;
    }

    void place(float itemWidth) {
        const ImGuiStyle& style = ImGui::GetStyle();
        if (!firstOnLine) {
            float nextX = curX + style.ItemSpacing.x;
            if (nextX + itemWidth > maxRightX) {
                ImGui::NewLine();
                curX = startX;
                firstOnLine = true;
            } else {
                ImGui::SameLine(0.0f, style.ItemSpacing.x);
                curX = nextX;
            }
        }
        curX += itemWidth;
        firstOnLine = false;
    }

    void finish() {
        if (!firstOnLine) {
            ImGui::NewLine();
            firstOnLine = true;
        }
    }
};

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
        const float lineH = ImGui::GetTextLineHeightWithSpacing();
        const float visibleWidth = std::max(160.0f, vp->WorkSize.x - style.WindowPadding.x * 2.0f);

        // Minimum 2 lines of text + vertical padding + horizontal scrollbar room
        const float minTwoLineBoxH = lineH * 2.0f + style.FramePadding.y * 2.0f + style.ScrollbarSize + 4.0f;
        const float minTwoLineTableH = ImGui::GetFrameHeightWithSpacing() + lineH * 2.0f + style.ScrollbarSize + 6.0f;

        // 1. Regex options row (Engine, Colorize, Step through all data) — wraps cleanly
        const FlavorSpec& curFlavor = flavors[flavorIdx];
        {
            WrapRow row(visibleWidth);

            float comboBoxW = std::min(230.0f, std::max(120.0f, visibleWidth - 70.0f));
            float comboTotalW = comboBoxW + ImGui::CalcTextSize("Engine").x + style.ItemInnerSpacing.x + 4.0f;
            row.place(comboTotalW);
            ImGui::SetNextItemWidth(comboBoxW);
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

            const char* colorLabel = "Colorize Regex & Output";
            float colorW = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(colorLabel).x + 6.0f;
            row.place(colorW);
            ImGui::Checkbox(colorLabel, &palette.colorizeEnabled);

            const char* allDataLabel = "Step through all data";
            float allDataW = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(allDataLabel).x + 6.0f;
            row.place(allDataW);
            if (ImGui::Checkbox(allDataLabel, &stepThroughAllData)) {
                dirty = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Trace across all subject offsets and attempts rather than stopping/skipping to matches");
            }

            row.finish();
        }

        // 2. Engine Modifiers (wrapped across as many lines as needed)
        if (!curFlavor.modifiers.empty()) {
            WrapRow modRow(visibleWidth);
            for (const auto& m : curFlavor.modifiers) {
                char label[96];
                std::snprintf(label, sizeof(label), "%c (%s)", m.flag, m.name);
                float modW = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(label).x + 8.0f;
                modRow.place(modW);

                bool enabled = (activeModifiers & m.bit) != 0;
                if (ImGui::Checkbox(label, &enabled)) {
                    if (enabled) activeModifiers |= m.bit;
                    else activeModifiers &= ~m.bit;
                    dirty = true;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", m.description);
            }
            modRow.finish();
        }

        // 3. Policy Guard controls (wrapped selectables/combos + Max Steps)
        if (ImGui::CollapsingHeader("Feature Policy Guard (Lookaround, Recursion, Backrefs, Nested Quantifiers)")) {
            const char* actions[] = {"Allow", "Warn", "Disable"};
            WrapRow polRow(visibleWidth);

            auto policyCombo = [&](const char* id, PolicyAction& val) {
                float boxW = 105.0f;
                float totalW = boxW + style.ItemInnerSpacing.x + ImGui::CalcTextSize(id).x + 8.0f;
                polRow.place(totalW);
                int v = static_cast<int>(val);
                ImGui::SetNextItemWidth(boxW);
                if (ImGui::Combo(id, &v, actions, IM_ARRAYSIZE(actions))) {
                    val = static_cast<PolicyAction>(v);
                    dirty = true;
                }
            };

            policyCombo("Lookahead", policy.lookahead);
            policyCombo("Lookbehind", policy.lookbehind);
            policyCombo("Recursion", policy.recursion);
            policyCombo("Backrefs", policy.backreference);
            policyCombo("Nested Quant.", policy.nestedQuantifier);

            float maxStepsBoxW = 115.0f;
            float maxStepsTotalW = maxStepsBoxW + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Max Steps").x + 8.0f;
            polRow.place(maxStepsTotalW);
            ImGui::SetNextItemWidth(maxStepsBoxW);
            if (ImGui::InputScalar("Max Steps", ImGuiDataType_U32, &policy.maxTraceSteps)) {
                dirty = true;
            }
            polRow.finish();
        }

        const TraceFrame* curFrame = nullptr;
        if (!traceRes.frames.empty()) {
            stepCursor = std::clamp(stepCursor, 0, static_cast<int>(traceRes.frames.size()) - 1);
            curFrame = &traceRes.frames[stepCursor];
        }

        float fieldWidth = std::max(180.0f, visibleWidth);
        float availH = ImGui::GetContentRegionAvail().y;
        float patternHeight = std::max(minTwoLineBoxH, availH * 0.14f);
        float subjectHeight = std::max(minTwoLineBoxH, availH * 0.24f);

        // 4. Pattern editor (minimum 2 lines, built-in scrollbars when text is long)
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + fieldWidth);
        ImGui::TextWrapped("Regular Expression Pattern:");
        ImGui::PopTextWrapPos();

        ImVec2 patPos = ImGui::GetCursorScreenPos();
        if (ImGui::InputTextMultiline("##Pattern", patternBuf, sizeof(patternBuf),
                                      ImVec2(fieldWidth, patternHeight),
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

        // 5. Subject / Target text editor (minimum 2 lines, built-in scrollbars when text is long)
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + fieldWidth);
        ImGui::TextWrapped("Target Text & Output Matches:");
        ImGui::PopTextWrapPos();

        ImVec2 subPos = ImGui::GetCursorScreenPos();
        if (ImGui::InputTextMultiline("##Subject", subjectBuf, sizeof(subjectBuf),
                                      ImVec2(fieldWidth, subjectHeight),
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

        // 6. Step transport controls (wrapped buttons + slider + wrapped status text)
        ImGui::Separator();
        {
            WrapRow stepRow(visibleWidth);
            auto addStepBtn = [&](const char* label, auto&& onClick) {
                float btnW = ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f + 4.0f;
                stepRow.place(btnW);
                if (ImGui::Button(label)) {
                    onClick();
                }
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
            float sliderBoxW = std::clamp(visibleWidth * 0.25f, 140.0f, 300.0f);
            float sliderTotalW = sliderBoxW + style.ItemInnerSpacing.x + ImGui::CalcTextSize("Step").x + 6.0f;
            stepRow.place(sliderTotalW);
            ImGui::SetNextItemWidth(sliderBoxW);
            ImGui::SliderInt("Step", &stepCursor, 0, maxIdx);
            stepRow.finish();
        }

        // Wrapped status / error line so long messages never clip off-screen
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + fieldWidth);
        if (!traceRes.error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.35f, 1.0f));
            ImGui::TextWrapped("Error: %s", traceRes.error.c_str());
            ImGui::PopStyleColor();
        } else if (curFrame) {
            ImGui::TextWrapped("Step %u/%zu | Pos %zu | %s%s%s",
                               curFrame->step + 1, traceRes.frames.size(), curFrame->subjPos,
                               curFrame->actionDesc.c_str(),
                               curFrame->isBacktrack ? " [BACKTRACK]" : "",
                               traceRes.truncated ? " [TRUNCATED]" : "");
        } else if (policyBlocked) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.35f, 1.0f));
            ImGui::TextWrapped("BLOCKED by Policy Guard");
            ImGui::PopStyleColor();
        } else {
            ImGui::TextWrapped("0 steps");
        }
        ImGui::PopTextWrapPos();

        // 7. Bottom split: Matches & Policy Guard Findings (minimum 2 data rows + scrollbars)
        float remainingH = ImGui::GetContentRegionAvail().y;
        bool sideBySide = (visibleWidth >= 720.0f);
        float panelW = sideBySide
            ? std::max(240.0f, (visibleWidth - style.ItemSpacing.x) * 0.5f)
            : fieldWidth;
        float panelH = sideBySide
            ? std::max(minTwoLineTableH + lineH * 1.5f, remainingH)
            : std::max(minTwoLineTableH + lineH * 1.5f, (remainingH - style.ItemSpacing.y) * 0.5f);

        // Matches panel
        if (ImGui::BeginChild("MatchesPanel", ImVec2(panelW, panelH), true, ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(120.0f, panelW - style.WindowPadding.x * 2.0f));
            ImGui::TextWrapped("Matches (%zu):", traceRes.matches.size());
            ImGui::PopTextWrapPos();

            float tblH = std::max(minTwoLineTableH, ImGui::GetContentRegionAvail().y);
            if (ImGui::BeginTable("MatchesTbl", 3,
                                  ImGuiTableFlags_Borders |
                                  ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_ScrollX |
                                  ImGuiTableFlags_ScrollY,
                                  ImVec2(0.0f, tblH))) {
                ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 36.0f);
                ImGui::TableSetupColumn("Span", ImGuiTableColumnFlags_WidthFixed, 95.0f);
                ImGui::TableSetupColumn("Matched Text", ImGuiTableColumnFlags_WidthStretch);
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
        }
        ImGui::EndChild();

        if (sideBySide) {
            ImGui::SameLine();
        }

        // Policy Guard Findings panel
        if (ImGui::BeginChild("PolicyPanel", ImVec2(panelW, panelH), true, ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(120.0f, panelW - style.WindowPadding.x * 2.0f));
            ImGui::TextWrapped("Policy Guard Findings (%zu):", policyFindings.size());
            ImGui::PopTextWrapPos();

            float tblH = std::max(minTwoLineTableH, ImGui::GetContentRegionAvail().y);
            if (ImGui::BeginTable("PolicyTbl", 3,
                                  ImGuiTableFlags_Borders |
                                  ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_ScrollX |
                                  ImGuiTableFlags_ScrollY,
                                  ImVec2(0.0f, tblH))) {
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 76.0f);
                ImGui::TableSetupColumn("Feature", ImGuiTableColumnFlags_WidthFixed, 120.0f);
                ImGui::TableSetupColumn("Details", ImGuiTableColumnFlags_WidthStretch);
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
