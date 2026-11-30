#include <jspdlog/jspdlog.h>

// Built with JSPDLOG_COMPILE_FAIL_CONTROL and the usual flags, this compiles. The failing target is built without C++
// exceptions, and the header must stop with its #error, which names the cause.
int main()
{
    return 0;
}
