#include <jspdlog/jspdlog.h>

#include <nlohmann/json.hpp>

// Built with JSPDLOG_COMPILE_FAIL_CONTROL, the valid line must compile. Without it: an nlohmann/json value needs
// jspdlog/nlohmann.h, and logging one without it must not compile, also where nlohmann converts to std::string_view.
int main()
{
    const nlohmann::json j = {{"a", 1}};
#ifdef JSPDLOG_COMPILE_FAIL_CONTROL
    const jspdlog::fields f{"v", j.dump()};
#else
    const jspdlog::fields f{"v", j};
#endif
    return f.empty() ? 1 : 0;
}
