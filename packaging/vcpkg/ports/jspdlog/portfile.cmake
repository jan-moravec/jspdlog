set(VCPKG_BUILD_TYPE release) # header-only

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO jan-moravec/jspdlog
    REF "v${VERSION}"
    SHA512 71712f61137c17ea4369e0a12f2f3ca622afaf024ee35604ad9c04da9355a936bc2b888fb0c904341f6173d69e6f0c09e865c8fe3d418815439ed25afed2540f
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
