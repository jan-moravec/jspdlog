// A component that logs under its own name through the sinks of the application, as a library or a DLL does.
//
// The rule that makes this work on every platform: the module that owns a sink creates the json_loggers for it, and
// other modules receive a json_logger, or clone one. A module that wrapped a sink it does not own, with the
// constructor, adopt or attach, would write lines whose fields end up inside the message where each module has its own
// copy of jspdlog, as Windows DLLs do.

#include <jspdlog/factories.h>

#include <string>
#include <utility>

namespace
{

// Stands for a component in a library of its own. It never sees a sink: it is given the application's logger.
class storage
{
public:
    explicit storage(const jspdlog::json_logger &app)
        : log_(app.clone("storage")) // its own name, the same sinks and bound fields
    {
        log_.set_level(jspdlog::level::debug); // the application's logger keeps its level
    }

    void save(const std::string &key) const
    {
        log_.debug({"key", key}, "saving");
        // {...,"logger":"storage","level":"debug","service":"checkout","key":"order-42","message":"saving"}
    }

private:
    jspdlog::json_logger log_;
};

} // namespace

int main()
{
    const auto app = jspdlog::make_stdout_logger("app").with({"service", "checkout"});
    const storage store(app);

    store.save("order-42");
    app.debug("not written: the application logs from info up");
    app.info({"orders", 1}, "done");
    return 0;
}
