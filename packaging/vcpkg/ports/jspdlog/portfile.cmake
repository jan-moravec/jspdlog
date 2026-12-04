set(VCPKG_BUILD_TYPE release) # header-only

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO jan-moravec/jspdlog
    REF "v${VERSION}"
    SHA512 f71168babb37fe53a866c7ca1e7fc0ab9063ae8e294e96cfb101470800031652ce12639170616178a250d5abe7eca7a5c9e416ce5d5741e1ac4619d75f77d7ad
    HEAD_REF main
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DJSPDLOG_BUILD_TESTS=OFF
        -DJSPDLOG_BUILD_EXAMPLES=OFF
        -DJSPDLOG_INSTALL=ON
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/jspdlog)

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/lib")
file(INSTALL "${CMAKE_CURRENT_LIST_DIR}/usage" DESTINATION "${CURRENT_PACKAGES_DIR}/share/${PORT}")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
