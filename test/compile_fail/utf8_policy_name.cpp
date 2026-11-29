// Built with JSPDLOG_COMPILE_FAIL_CONTROL, the file must compile. Without it:
// JSPDLOG_UTF8_POLICY is defined, which is not a setting. The header must reject it with an #error instead of ignoring
// it, whatever its value.
#ifndef JSPDLOG_COMPILE_FAIL_CONTROL
#define JSPDLOG_UTF8_POLICY 1
#endif

#include <jspdlog/jspdlog.h>

int main()
{
    const jspdlog::fields f{"v", 1};
    return f.empty() ? 1 : 0;
}
