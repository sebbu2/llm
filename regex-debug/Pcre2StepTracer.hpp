#pragma once
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <string>
#include <vector>
#include <cstdint>

struct TraceStep {
    uint32_t stepIndex;
    size_t   patternOffset;
    size_t   patternLength;
    size_t   subjectStart;
    size_t   subjectCursor;
    int      captureTop;
    bool     isBacktrack;
    std::vector<std::pair<size_t, size_t>> captures; // [start, end) per group
};

struct TraceSession {
    bool compiled = false;
    bool matched  = false;
    bool abortedByStepLimit = false;
    std::string errorMessage;
    size_t errorOffset = 0;
    std::vector<TraceStep> steps;
};

class Pcre2StepTracer {
public:
    static TraceSession run(const std::string& pattern,
                            const std::string& subject,
                            uint32_t compileOptions,
                            uint32_t matchOptions,
                            uint32_t maxSteps) {
        TraceSession session;
        int errCode = 0;
        PCRE2_SIZE errOffset = 0;

        // PCRE2_AUTO_CALLOUT injects trace hooks around every token/branch
        uint32_t opts = compileOptions | PCRE2_AUTO_CALLOUT;
        pcre2_code* re = pcre2_compile(
            reinterpret_cast<PCRE2_SPTR>(pattern.c_str()),
            pattern.size(),
            opts,
            &errCode,
            &errOffset,
            nullptr
        );

        if (!re) {
            PCRE2_UCHAR buf[256];
            pcre2_get_error_message(errCode, buf, sizeof(buf));
            session.errorMessage = reinterpret_cast<char*>(buf);
            session.errorOffset = errOffset;
            return session;
        }
        session.compiled = true;

        struct ContextData {
            TraceSession* session;
            uint32_t maxSteps;
            size_t lastSubjectPos = 0;
        } ctxData{ &session, maxSteps, 0 };

        pcre2_match_context* mctx = pcre2_match_context_create(nullptr);
        pcre2_set_callout(mctx, [](pcre2_callout_block* cb, void* userPtr) -> int {
            auto* ctx = static_cast<ContextData*>(userPtr);
            if (ctx->session->steps.size() >= ctx->maxSteps) {
                ctx->session->abortedByStepLimit = true;
                return PCRE2_ERROR_CALLOUT; // Abort safely on ReDoS
            }

            TraceStep step;
            step.stepIndex     = static_cast<uint32_t>(ctx->session->steps.size());
            step.patternOffset = cb->pattern_position;
            step.patternLength = cb->next_item_length;
            step.subjectStart  = cb->start_match;
            step.subjectCursor = cb->current_position;
            step.captureTop    = cb->capture_top;
            step.isBacktrack   = (cb->current_position < ctx->lastSubjectPos);
            ctx->lastSubjectPos = cb->current_position;

            for (int g = 1; g < cb->capture_top; ++g) {
                PCRE2_SIZE s = cb->offset_vector[2 * g];
                PCRE2_SIZE e = cb->offset_vector[2 * g + 1];
                if (s == PCRE2_UNSET || e == PCRE2_UNSET) {
                    step.captures.emplace_back(std::string::npos, std::string::npos);
                } else {
                    step.captures.emplace_back(s, e);
                }
            }
            ctx->session->steps.push_back(std::move(step));
            return 0; // Continue matching
        }, &ctxData);

        pcre2_match_data* mdata = pcre2_match_data_create_from_pattern(re, nullptr);
        int rc = pcre2_match(
            re,
            reinterpret_cast<PCRE2_SPTR>(subject.c_str()),
            subject.size(),
            0,
            matchOptions,
            mdata,
            mctx
        );

        session.matched = (rc >= 0);
        if (rc < 0 && rc != PCRE2_ERROR_NOMATCH && rc != PCRE2_ERROR_CALLOUT) {
            PCRE2_UCHAR buf[256];
            pcre2_get_error_message(rc, buf, sizeof(buf));
            session.errorMessage = reinterpret_cast<char*>(buf);
        }

        pcre2_match_data_free(mdata);
        pcre2_match_context_free(mctx);
        pcre2_code_free(re);
        return session;
    }
};
