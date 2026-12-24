cmake_minimum_required(VERSION 3.21)
project(233View VERSION 2.3.0 LANGUAGES C CXX)

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus)
    add_compile_definitions(_UNICODE UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

option(V233_BUILD_APP "构建 Qt 看图器" ON)

set(V233_CORE_SOURCES
    src/core/src/psd.cpp
    src/core/src/psd_composite.cpp
    src/core/src/image_wic.cpp
    src/core/src/pdf.cpp
    src/core/src/ai_convert.cpp
    src/core/src/decoder_registry.cpp
    # 3D（V2.0）：统一 Scene + 软件光栅 + 各格式适配
    src/core/src/scene3d_load.cpp
    src/core/src/scene3d_raster.cpp
    src/core/src/scene3d_fbx.cpp
    src/core/src/scene3d_gltf.cpp
    src/core/src/scene3d_obj.cpp
)
set(V233_CORE_LIBS windowscodecs ole32 oleaut32 shlwapi)

# ------------------------------------------------------- 解码器插件公共依赖
# ABI 头：插件与宿主共用的唯一契约
add_library(v233_decoder_api INTERFACE)
target_include_directories(v233_decoder_api INTERFACE src/decoder_api)

# ------------------------------------------------------------------ miniz
# 需要两份：看图器用 /MD，shell 扩展用 /MT，运行库混用会 LNK2038 / __imp_ 未解析。
set(MINIZ_SOURCES
    third_party/miniz/miniz.c
    third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c
    third_party/miniz/miniz_zip.c
)

add_library(miniz STATIC ${MINIZ_SOURCES})
target_include_directories(miniz PUBLIC third_party/miniz)
if(MSVC)
    target_compile_options(miniz PRIVATE /W0)
    target_compile_definitions(miniz PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
    set_target_properties(miniz PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

add_library(miniz_mt STATIC ${MINIZ_SOURCES})
target_include_directories(miniz_mt PUBLIC third_party/miniz)
if(MSVC)
    target_compile_options(miniz_mt PRIVATE /W0)
    target_compile_definitions(miniz_mt PUBLIC MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
    set_target_properties(miniz_mt PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        OUTPUT_NAME "miniz_mt")
endif()

# ------------------------------------------- core（/MD，给看图器与命令行用）
add_library(v233_core STATIC ${V233_CORE_SOURCES})
set_target_properties(v233_core PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
target_include_directories(v233_core PUBLIC src/core/include src/decoder_api third_party)
target_link_libraries(v233_core PUBLIC ${V233_CORE_LIBS} miniz)

# ----------------------------- core（/MT，给 shell 扩展用，不依赖 VC 运行库）
add_library(v233_core_mt STATIC ${V233_CORE_SOURCES})
set_target_properties(v233_core_mt PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded" OUTPUT_NAME "v233_core_mt")
target_include_directories(v233_core_mt PUBLIC src/core/include src/decoder_api third_party)
target_link_libraries(v233_core_mt PUBLIC ${V233_CORE_LIBS} miniz_mt)

# --------------------------------------------------------- 解码器插件（/MT）
# 关键：插件必须是 /MT 且静态链接 core。
# 因为缩略图路径跑在 dllhost.exe 里，目标机器可能没有 VC 运行时 ——
# 一旦插件是 /MD，整个"零依赖"的性质就没了。
add_library(v233_decoder_psd SHARED
    src/decoders/psd/psd_decoder.cpp
    src/decoders/decoder.def
)
set_target_properties(v233_decoder_psd PROPERTIES
    OUTPUT_NAME "v233_decoder_psd"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded"
    # 插件统一输出到 build/decoders/，构建脚本原样拷进 dist/decoders/
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
)
target_link_libraries(v233_decoder_psd PRIVATE v233_core_mt v233_decoder_api)

# PDF / AI / EPS 插件
add_library(v233_decoder_pdf SHARED
    src/decoders/pdf/pdf_decoder.cpp
    src/decoders/decoder.def
)
set_target_properties(v233_decoder_pdf PROPERTIES
    OUTPUT_NAME "v233_decoder_pdf"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
)
target_link_libraries(v233_decoder_pdf PRIVATE v233_core_mt v233_decoder_api)

# SVG 插件（要调 233Render.exe，自己需要 WIC 解 PNG）
add_library(v233_decoder_svg SHARED
    src/decoders/svg/svg_decoder.cpp
    src/decoders/decoder.def
)
set_target_properties(v233_decoder_svg PROPERTIES
    OUTPUT_NAME "v233_decoder_svg"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
)
target_link_libraries(v233_decoder_svg PRIVATE v233_core_mt v233_decoder_api)

# 3D 插件（V2.0）：FBX / glTF / GLB / OBJ / STL
add_library(v233_decoder_scene3d SHARED
    src/decoders/scene3d/scene3d_decoder.cpp
    src/decoders/decoder.def
)
set_target_properties(v233_decoder_scene3d PROPERTIES
    OUTPUT_NAME "v233_decoder_scene3d"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/decoders"
)
target_link_libraries(v233_decoder_scene3d PRIVATE v233_core_mt v233_decoder_api)

# -------------------------------------------------------------- psd_dump
add_executable(psd_dump src/tools/psd_dump.cpp)
target_link_libraries(psd_dump PRIVATE v233_core)

# ------------------------------------------------------------------ ufbx
# FBX 解析：单文件、MIT。同样要编两份（/MD 给 exe，/MT 给 shell 扩展）。
add_library(ufbx STATIC third_party/ufbx/ufbx.c)
target_include_directories(ufbx PUBLIC third_party/ufbx)
if(MSVC)
    target_compile_options(ufbx PRIVATE /W0)
    target_compile_definitions(ufbx PRIVATE _CRT_SECURE_NO_WARNINGS)
    set_target_properties(ufbx PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

# /MT 版：core_mt（给 shell 扩展与 3D 插件）要静态 CRT，不能混链
add_library(ufbx_mt STATIC third_party/ufbx/ufbx.c)
target_include_directories(ufbx_mt PUBLIC third_party/ufbx)
if(MSVC)
    target_compile_options(ufbx_mt PRIVATE /W0)
    target_compile_definitions(ufbx_mt PRIVATE _CRT_SECURE_NO_WARNINGS)
    set_target_properties(ufbx_mt PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded"
        OUTPUT_NAME "ufbx_mt")
endif()

# 3D 适配器（scene3d_*.cpp）需要 ufbx；两份 core 各链对应运行库的那份
target_link_libraries(v233_core PUBLIC ufbx)
target_link_libraries(v233_core_mt PUBLIC ufbx_mt)

# ------------------------------------------------------- scene3d_probe
add_executable(scene3d_probe src/tools/scene3d_probe.cpp)
target_link_libraries(scene3d_probe PRIVATE v233_core)

# ------------------------------------------------------------- pdf_probe
add_executable(pdf_probe src/tools/pdf_probe.cpp)
target_link_libraries(pdf_probe PRIVATE v233_core)

# ------------------------------------------------------------- fbx_probe
add_executable(fbx_probe src/tools/fbx_probe.cpp)
target_link_libraries(fbx_probe PRIVATE ufbx)

# --------------------------------------------------------- decoder_probe
add_executable(decoder_probe src/tools/decoder_probe.cpp)
add_executable(png_probe src/tools/png_probe.cpp)
target_link_libraries(png_probe PRIVATE windowscodecs ole32 oleaut32)
target_link_libraries(decoder_probe PRIVATE v233_core)

if(BUILD_TESTING AND WIN32)
    add_test(NAME thumbnail_registration COMMAND ${CMAKE_COMMAND}
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/registration.cmake")
    add_executable(thumb_package_logo_match_test tests/thumb_package_logo_match.cpp)
    target_link_libraries(thumb_package_logo_match_test PRIVATE bcrypt)
    add_test(NAME thumb_package_logo_match COMMAND thumb_package_logo_match_test)
endif()

# ----------------------------------------------------- shell thumbnail DLL
add_library(233ViewThumb SHARED
    src/thumb/thumb_provider.cpp
    src/thumb/thumb.def
)
set_target_properties(233ViewThumb PROPERTIES
    OUTPUT_NAME "233View.Thumb"
    PREFIX ""
    MSVC_RUNTIME_LIBRARY "MultiThreaded"
)
target_link_libraries(233ViewThumb PRIVATE v233_core_mt gdiplus bcrypt)

# ------------------------------------------------------------- Qt 看图器
if(V233_BUILD_APP)
    find_package(Qt6 6.5 COMPONENTS Widgets Gui Svg Concurrent Network QUIET)
    if(Qt6_FOUND)
        enable_language(RC)
        set(CMAKE_AUTOMOC ON)

        # 版本号 / 署名唯一来源：project(... VERSION ...) + 下面的 set(V233_*)。
        # 产出 version.h（关于页与日志）与 version.rc（exe 属性 VERSIONINFO）。
        string(TIMESTAMP V233_BUILD_ID "%Y%m%d")
        set(V233_AUTHOR         "OUTMAN_2026")
        set(V233_COPYRIGHT_YEAR "2026")
        set(V233_PRODUCT_NAME   "233VIEW")
        set(V233_APP_NAME       "233View")
        configure_file(resources/version.h.in
                       "${CMAKE_BINARY_DIR}/gen/v233/version.h" @ONLY)
        configure_file(resources/version.rc.in
                       "${CMAKE_BINARY_DIR}/gen/v233/version.rc" @ONLY)

        # Track the generated header explicitly for the same localized MSVC
        # builds. A version bump must update the UI and updater together.
        set_property(SOURCE src/app/main.cpp src/app/branding.cpp src/app/agent_pipe.cpp
            src/app/settings_window.cpp src/app/updater.cpp src/mcp/main.cpp
            APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/v233/version.h")
        # Keep the translation table a build input even if MSVC's localized
        # /showIncludes output isn't recognized by Ninja.
        set_property(SOURCE src/app/i18n.cpp APPEND PROPERTY OBJECT_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/app/i18n_table.inc")
        add_executable(233View WIN32
            resources/233view.rc
            "${CMAKE_BINARY_DIR}/gen/v233/version.rc"
            resources/233view.qrc
            # 233view.rc 里内联引用了这个 .ico，但 CMake 解析不出这层依赖：
            # 只改图标不会触发 RC 重编，exe 里会一直嵌着旧图标。列进来让 ninja 追踪。
            resources/233view.ico
            src/app/main.cpp
            src/app/file_session.cpp
            src/app/file_actions.cpp
            src/app/log.cpp
            src/app/log.h
            src/app/image_loader.cpp
            src/app/image_loader.h
            src/app/cache_store.cpp
            src/app/settings_data.cpp
            src/app/settings_data.h
            src/app/settings_window.cpp
            src/app/settings_window.h
            src/app/explorer_cache.cpp
            src/app/explorer_cache.h
            src/app/i18n.cpp
            src/app/i18n.h
            src/app/i18n_table.inc
            src/app/default_app.cpp
            src/app/default_app.h
            src/app/branding.cpp
            src/app/branding.h
            src/app/wiki.cpp
            src/app/wiki.h
            src/app/ui/theme.cpp
            src/app/ui/theme.h
            src/app/ui/icons.cpp
            src/app/ui/icons.h
            src/app/canvas_widget.cpp
            src/app/canvas_widget.h
            src/app/edge_overlay.cpp
            src/app/edge_overlay.h
            src/app/open_with.cpp
            src/app/open_with.h
            src/app/mcp_control.cpp
            src/app/mcp_control.h
            src/app/agent_pipe.cpp
            src/app/agent_pipe.h
            src/app/updater.cpp
            src/app/updater.h
        )
        set_target_properties(233View PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
            AUTORCC ON)
        target_include_directories(233View PRIVATE "${CMAKE_BINARY_DIR}/gen")
        target_link_libraries(233View PRIVATE v233_core Qt6::Widgets Qt6::Gui Qt6::Svg Qt6::Concurrent Qt6::Network dwmapi ole32 shell32 uuid)

        # SVG 等格式的离屏渲染器：缩略图扩展在 dllhost 里不能链 Qt，只能外部调用它
        add_executable(233Render WIN32 src/tools/render_helper.cpp)
        set_target_properties(233Render PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
        target_link_libraries(233Render PRIVATE Qt6::Gui ole32 oleaut32)

        if(BUILD_TESTING AND WIN32)
            add_executable(orbit_test tests/orbit_test.cpp
                src/app/canvas_widget.cpp src/app/canvas_widget.h src/app/ui/theme.cpp)
            target_include_directories(orbit_test PRIVATE src/app)
            target_link_libraries(orbit_test PRIVATE v233_core Qt6::Widgets)
            add_test(NAME viewer_3d_orbit COMMAND "${CMAKE_COMMAND}" -E env
                "PATH=$<TARGET_FILE_DIR:Qt6::Core>;$ENV{PATH}"
                "$<TARGET_FILE:orbit_test>")

            add_executable(file_actions_test tests/file_actions_test.cpp
                src/app/file_actions.cpp src/app/file_session.cpp src/app/i18n.cpp
                src/app/ui/theme.cpp src/app/image_loader.cpp src/app/cache_store.cpp)
            target_include_directories(file_actions_test PRIVATE src/app)
            target_link_libraries(file_actions_test PRIVATE v233_core Qt6::Widgets ole32 shell32 uuid)
            add_dependencies(file_actions_test 233Render v233_decoder_pdf)
            add_test(NAME viewer_file_actions COMMAND "${CMAKE_COMMAND}" -E env
                "PATH=$<TARGET_FILE_DIR:Qt6::Core>;$ENV{PATH}"
                "$<TARGET_FILE:file_actions_test>" "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/ai/boards-3.ai")

            add_executable(updater_test tests/updater_test.cpp src/app/updater.cpp
                src/app/updater.h src/app/i18n.cpp src/app/log.cpp)
            target_include_directories(updater_test PRIVATE src/app "${CMAKE_BINARY_DIR}/gen")
            target_link_libraries(updater_test PRIVATE Qt6::Core Qt6::Network)
            add_test(NAME updater_versions COMMAND "${CMAKE_COMMAND}" -E env
                "PATH=$<TARGET_FILE_DIR:Qt6::Core>;$ENV{PATH}" "$<TARGET_FILE:updater_test>")

            # Keep the synthetic decoder out of the shipping decoders directory.
            set(test_dir "${CMAKE_BINARY_DIR}/routing-test")
            add_library(retry_decoder SHARED tests/retry_decoder.cpp)
            target_link_libraries(retry_decoder PRIVATE v233_decoder_api)
            set_target_properties(retry_decoder PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${test_dir}/decoders")
            add_executable(image_routing_test tests/image_routing.cpp src/app/image_loader.cpp src/app/cache_store.cpp)
            set_target_properties(image_routing_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${test_dir}")
            target_include_directories(image_routing_test PRIVATE src/app)
            target_link_libraries(image_routing_test PRIVATE v233_core Qt6::Gui)
            foreach(dependency 233ViewThumb 233Render v233_decoder_svg v233_decoder_scene3d
                               v233_decoder_pdf v233_decoder_psd)
                add_dependencies(image_routing_test ${dependency})
            endforeach()
            add_dependencies(image_routing_test retry_decoder)
            # PDFium is loaded by path next to each test executable.
            foreach(test_target file_actions_test image_routing_test)
                add_custom_command(TARGET ${test_target} POST_BUILD
                    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdfium/bin/pdfium.dll"
                        "$<TARGET_FILE_DIR:${test_target}>/pdfium.dll"
                    VERBATIM)
            endforeach()
            add_test(NAME image_routing COMMAND ${CMAKE_COMMAND}
                "-DAPP=$<TARGET_FILE:image_routing_test>"
                "-DQT_BIN=$<TARGET_FILE_DIR:Qt6::Core>"
                "-DBIN=$<TARGET_FILE_DIR:233ViewThumb>"
                "-DDECODERS=$<TARGET_FILE_DIR:v233_decoder_svg>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/run_image_routing.cmake")
        endif()

        # ---------------------------------------------------- MCP 只读服务 (V1.1)
        # 独立进程：AI 客户端 spawn 它，stdio 一行一条 JSON-RPC。
        # 只读面（list/info/render/doctor）。控制台子系统，不建窗口。
        add_executable(233View.Mcp
            src/mcp/main.cpp
            src/mcp/tools.cpp
            src/mcp/tools.h
            src/app/image_loader.cpp
            src/app/image_loader.h
            src/app/open_with.cpp
            src/app/open_with.h
            src/app/cache_store.cpp
            src/app/settings_data.cpp
            src/app/settings_data.h
            src/app/log.cpp
            src/app/log.h
            src/app/mcp_control.cpp
            src/app/mcp_control.h
            src/app/agent_pipe.cpp
            src/app/agent_pipe.h
        )
        set_target_properties(233View.Mcp PROPERTIES
            MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
            OUTPUT_NAME "233View.Mcp")
        target_include_directories(233View.Mcp PRIVATE src/app "${CMAKE_BINARY_DIR}/gen")
        target_link_libraries(233View.Mcp PRIVATE v233_core Qt6::Core Qt6::Gui)
    else()
        message(STATUS "未找到 Qt6，跳过看图器（只构建 core / thumb / psd_dump）")
    endif()
endif()
