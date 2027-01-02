#!/usr/bin/env bash
# Merges the clang-coverage test profiles into coverage.lcov and prints a summary.
# Only the library headers are counted: _deps/, build/, test/ and example/ are excluded.
set -euo pipefail
shopt -s nullglob

BUILD_DIR=build/clang-coverage
IGNORE='(_deps|build|test|example)/'

llvm-profdata-23 merge -sparse "$BUILD_DIR"/profiles/*.profraw -o "$BUILD_DIR/merged.profdata"

# llvm-cov counts only the binaries it is given, so every test executable and the two shared libraries the dlclose and modules tests load belong
# here. A candidate that is missing is reported, so a renamed target does not drop out of the report without a word.
CANDIDATES=(
    "$BUILD_DIR/test/jspdlog_tests"
    "$BUILD_DIR/test/jspdlog_assert_tests"
    "$BUILD_DIR/test/jspdlog_nortti_tests"
    "$BUILD_DIR/test/jspdlog_error_handler_tests"
    "$BUILD_DIR/test/jspdlog_terminate_test"
    "$BUILD_DIR/test/jspdlog_nlohmann_interop_test"
    "$BUILD_DIR/test/jspdlog_rapidjson_interop_test"
    "$BUILD_DIR/test/jspdlog_boost_json_interop_test"
    "$BUILD_DIR/test/jspdlog_glaze_interop_test"
    "$BUILD_DIR/test/jspdlog_dlclose_fork_test"
    "$BUILD_DIR/test/libjspdlog_test_module.so"
    "$BUILD_DIR/test/modules/jspdlog_modules_test"
    "$BUILD_DIR/test/modules/libjspdlog_test_shared.so"
    "$BUILD_DIR"/test/fuzz/fuzz_replay_*
)
OBJECTS=()
for candidate in "${CANDIDATES[@]}"; do
    if [[ -f "$candidate" ]]; then
        if ((${#OBJECTS[@]} == 0)); then
            OBJECTS+=("$candidate")
        else
            OBJECTS+=(-object "$candidate")
        fi
    else
        echo "::warning::coverage: $candidate is missing"
    fi
done
if ((${#OBJECTS[@]} == 0)); then
    echo "::error::coverage: no test executable found in $BUILD_DIR"
    exit 1
fi

llvm-cov-23 export -format=lcov \
    -instr-profile="$BUILD_DIR/merged.profdata" \
    -ignore-filename-regex="$IGNORE" \
    "${OBJECTS[@]}" >coverage.lcov
echo "::group::Coverage summary (header only)"
llvm-cov-23 report \
    -instr-profile="$BUILD_DIR/merged.profdata" \
    -ignore-filename-regex="$IGNORE" \
    "${OBJECTS[@]}"
echo "::endgroup::"
