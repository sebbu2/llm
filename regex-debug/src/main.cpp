#include <SDL.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_sdl2.h>
#include <imgui_impl_sdlrenderer2.h>

#include <string>
#include <vector>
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

    // Compute line and x offset per line for spans crossing newlines
    size_t cur = startByte;
    while (cur < endByte) {
        size_t lineStart = text.rfind('\n', cur);
        lineStart = (lineStart == std::string::npos) ? 0 : lineStart + 1;

        size_t lineEnd = text.find('\n', cur);
        if (lineEnd == std::string::npos) lineEnd = text.size();

        size_t segEnd = std::min(endByte, lineEnd);

        // Count preceding newlines for Y coordinate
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

int main(int argc, char* argv[]) {
    (void)argc; (void)argv;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return 1;

    SDL_Window* window = SDL_CreateWindow(
        "Regex Coach — Offline Multi-Engine NFA Debugger",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        1360, 880,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI
    );
    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);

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

        traceRes = InstrumentedNfaTracer::trace(pat, subj, spec, activeModifiers, policy.maxTraceSteps);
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

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("RegexCoachMain", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        // Top bar: Engine selector, modifiers, and color toggle
        const FlavorSpec& curFlavor = flavors[flavorIdx];
        ImGui::SetNextItemWidth(230.0f);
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

        ImGui::SameLine();
        ImGui::Checkbox("Colorize Regex & Output", &palette.colorizeEnabled);

        ImGui::SameLine();
        ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
        ImGui::SameLine();

        for (const auto& m : curFlavor.modifiers) {
            bool enabled = (activeModifiers & m.bit) != 0;
            char label[64];
            std::snprintf(label, sizeof(label), "%c (%s)", m.flag, m.name);
            if (ImGui::Checkbox(label, &enabled)) {
                if (enabled) activeModifiers |= m.bit;
                else activeModifiers &= ~m.bit;
                dirty = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", m.description);
            ImGui::SameLine();
        }
        ImGui::NewLine();

        // Policy Guard controls (Warn / Disable costly features)
        if (ImGui::CollapsingHeader("Feature Policy Guard (Lookaround, Recursion, Backrefs, Nested Quantifiers)")) {
            const char* actions[] = {"Allow", "Warn", "Disable"};
            auto policyCombo = [&](const char* id, PolicyAction& val) {
                int v = static_cast<int>(val);
                ImGui::SetNextItemWidth(110.0f);
                if (ImGui::Combo(id, &v, actions, IM_ARRAYSIZE(actions))) {
                    val = static_cast<PolicyAction>(v);
                    dirty = true;
                }
                ImGui::SameLine();
            };
            policyCombo("Lookahead", policy.lookahead);
            policyCombo("Lookbehind", policy.lookbehind);
            policyCombo("Recursion", policy.recursion);
            policyCombo("Backrefs", policy.backreference);
            policyCombo("Nested Quant.", policy.nestedQuantifier);
            ImGui::SetNextItemWidth(120.0f);
            if (ImGui::InputScalar("Max Steps", ImGuiDataType_U32, &policy.maxTraceSteps)) {
                dirty = true;
            }
        }

        const TraceFrame* curFrame = nullptr;
        if (!traceRes.frames.empty()) {
            stepCursor = std::clamp(stepCursor, 0, static_cast<int>(traceRes.frames.size()) - 1);
            curFrame = &traceRes.frames[stepCursor];
        }

        // Pattern editor with live token highlight
        ImGui::Text("Regular Expression Pattern:");
        ImVec2 patPos = ImGui::GetCursorScreenPos();
        if (ImGui::InputTextMultiline("##Pattern", patternBuf, sizeof(patternBuf),
                                      ImVec2(-1.0f, 84.0f), ImGuiInputTextFlags_AllowTabInput)) {
            dirty = true;
        }
        if (palette.colorizeEnabled && curFrame) {
            renderSpanOverlay(ImGui::GetWindowDrawList(),
                              ImVec2(patPos.x + ImGui::GetStyle().FramePadding.x,
                                     patPos.y + ImGui::GetStyle().FramePadding.y),
                              patternBuf, curFrame->patOffset, curFrame->patOffset + curFrame->patLength,
                              palette.activeStepTokenBg);
        }

        // Subject / Output editor with match & group coloring
        ImGui::Text("Target Text & Output Matches:");
        ImVec2 subPos = ImGui::GetCursorScreenPos();
        if (ImGui::InputTextMultiline("##Subject", subjectBuf, sizeof(subjectBuf),
                                      ImVec2(-1.0f, 150.0f), ImGuiInputTextFlags_AllowTabInput)) {
            dirty = true;
        }
        if (palette.colorizeEnabled) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 innerOrigin(subPos.x + ImGui::GetStyle().FramePadding.x,
                               subPos.y + ImGui::GetStyle().FramePadding.y);

            // Highlight full matches
            for (const auto& m : traceRes.matches) {
                renderSpanOverlay(dl, innerOrigin, subjectBuf, m.start, m.end, palette.groupColors[0]);
            }
            // Highlight current step span & capture groups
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

        // Step transport controls
        ImGui::Separator();
        if (ImGui::Button("|< Reset")) stepCursor = 0;
        ImGui::SameLine();
        if (ImGui::Button("< Step Back")) stepCursor = std::max(0, stepCursor - 1);
        ImGui::SameLine();
        if (ImGui::Button("Step Forward >")) {
            stepCursor = std::min(std::max(0, static_cast<int>(traceRes.frames.size()) - 1), stepCursor + 1);
        }
        ImGui::SameLine();
        if (ImGui::Button("Next Backtrack >>")) {
            for (int i = stepCursor + 1; i < static_cast<int>(traceRes.frames.size()); ++i) {
                if (traceRes.frames[i].isBacktrack) { stepCursor = i; break; }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(">| End")) {
            stepCursor = std::max(0, static_cast<int>(traceRes.frames.size()) - 1);
        }

        ImGui::SameLine();
        int maxIdx = std::max(0, static_cast<int>(traceRes.frames.size()) - 1);
        ImGui::SetNextItemWidth(320.0f);
        ImGui::SliderInt("Step", &stepCursor, 0, maxIdx);

        ImGui::SameLine();
        if (curFrame) {
            ImGui::Text("Step %u/%zu | Pos %zu | %s%s",
                        curFrame->step + 1, traceRes.frames.size(), curFrame->subjPos,
                        curFrame->actionDesc.c_str(),
                        curFrame->isBacktrack ? " [BACKTRACK]" : "");
        } else if (policyBlocked) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "BLOCKED by Policy Guard");
        } else {
            ImGui::Text("0 steps");
        }

        // Bottom split: Matched spans & Policy diagnostics
        ImGui::Columns(2, "BottomSplit", true);
        ImGui::Text("Matches (%zu):", traceRes.matches.size());
        if (ImGui::BeginTable("MatchesTbl", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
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

        ImGui::NextColumn();
        ImGui::Text("Policy Guard Findings (%zu):", policyFindings.size());
        if (ImGui::BeginTable("PolicyTbl", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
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
