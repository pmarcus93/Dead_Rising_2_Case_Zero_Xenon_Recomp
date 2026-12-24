# The signing shell around the iPad build (tools/build_ios.sh runs it). Ninja compiles the
# game; only Xcode can get a provisioning profile for a personal team. So this project
# builds an app with an empty main, puts the real executable in its place, and lets Xcode
# sign the result.
cmake_minimum_required(VERSION 3.20)
project(CaseZeroPad C)
set(CZ_RUNTIME "" CACHE FILEPATH "The compiled cz_runtime")
set(CZ_BUNDLE_ID "io.github.pmarcus93.casezeropad" CACHE STRING "Bundle identifier")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../../VERSION" CZ_VERSION LIMIT_COUNT 1)
file(WRITE "${CMAKE_BINARY_DIR}/stub.c" "int main(void) { return 0; }\n")
file(WRITE "${CMAKE_BINARY_DIR}/cz_defaults.env" "CZ_VKDRAW=1\nCZ_NO_XLIVE=1\n")
set(RES "${CMAKE_BINARY_DIR}/cz_defaults.env"
    "${CMAKE_CURRENT_SOURCE_DIR}/../release/vs_recipes.bin"
    "${CMAKE_BINARY_DIR}/Assets.xcassets")   # the icon, from make_icon.swift
add_executable(CaseZero MACOSX_BUNDLE "${CMAKE_BINARY_DIR}/stub.c" ${RES})
set_source_files_properties(${RES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
add_custom_command(TARGET CaseZero POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy "${CZ_RUNTIME}" "$<TARGET_FILE:CaseZero>")
set_target_properties(CaseZero PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    XCODE_ATTRIBUTE_INFOPLIST_FILE "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${CZ_BUNDLE_ID}"
    XCODE_ATTRIBUTE_MARKETING_VERSION "${CZ_VERSION}"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "2"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
    XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_SOURCE_DIR}/casezero.entitlements")
