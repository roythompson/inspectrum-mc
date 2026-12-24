set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
list(APPEND CMAKE_MODULE_PATH ${CMAKE_SOURCE_DIR}/cmake/Modules)

# For OSX - don't clear RPATH on install
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)

if (MSVC)
    #force std::complex<> typedefs in liquiddsp
    add_definitions(-D_LIBCPP_COMPLEX)

    #enable math definitions in math.h
    add_definitions(-D_USE_MATH_DEFINES)

    #build a graphical application without the console
    option(BUILD_WIN32 "Build win32 app, false for console" TRUE)
    if (BUILD_WIN32)
        set(EXE_ARGS WIN32)
        set(CMAKE_EXE_LINKER_FLAGS "/entry:mainCRTStartup ${CMAKE_EXE_LINKER_FLAGS}")
    endif (BUILD_WIN32)
endif (MSVC)

if (NOT CMAKE_CXX_FLAGS)
    set(CMAKE_CXX_FLAGS "-O2")
endif (NOT CMAKE_CXX_FLAGS)

# This only works in cmake >3.1
set(CMAKE_CXX_STANDARD 14)

list(APPEND inspectrum_sources 
    abstractsamplesource.cpp
    alignedsamplesource.cpp
    annotationdialog.cpp
    annotationtimeline.cpp
    amplitudedemod.cpp
    cursor.cpp
    cursors.cpp
    dockpanels.cpp
    main.cpp
    fft.cpp
    frequencydemod.cpp
    mainwindow.cpp
    metadatapanel.cpp
    inputsource.cpp
    periodogram.cpp
    periodogramdensity.cpp
    periodogrampanel.cpp
    axisformat.cpp
    phasedemod.cpp
    plot.cpp
    plots.cpp
    plotview.cpp
    samplebuffer.cpp
    samplesource.cpp
    sigmfcollection.cpp
    sigmfnamespace.cpp
    spectrogramcontrols.cpp
    spectrogramplot.cpp
    spectrogramcolormap.cpp
    spectrumline.cpp
    threshold.cpp
    timelinemagnitude.cpp
    traceplot.cpp
    tuner.cpp
    tunertransform.cpp
    util.cpp
    ${PROJECT_SOURCE_DIR}/resources/inspectrum.qrc
)

if (APPLE)
    option(BUILD_MACOS_BUNDLE "Build inspectrum-mc as a macOS application bundle" ON)
    if (BUILD_MACOS_BUNDLE)
        set(inspectrum_macos_icon ${PROJECT_SOURCE_DIR}/resources/inspectrum-mc.icns)
        set_source_files_properties(${inspectrum_macos_icon} PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources"
        )
        list(APPEND inspectrum_sources ${inspectrum_macos_icon})
        list(APPEND EXE_ARGS MACOSX_BUNDLE)
    endif()
endif()

find_package(Qt6 COMPONENTS Core Concurrent Widgets)
if (NOT Qt6_FOUND)
    find_package(Qt5 REQUIRED COMPONENTS Core Concurrent Widgets)
endif()
find_package(FFTW REQUIRED)
find_package(Liquid REQUIRED)
find_package(Threads REQUIRED)

# The 3D spectrum renders through Qt RHI (QRhiWidget, Qt 6.7) with build-time shaders.
option(ENABLE_3D_SPECTRUM "Build the 3D spectrum panel when Qt supports it" ON)
set(INSPECTRUM_3D_SPECTRUM OFF)
if (ENABLE_3D_SPECTRUM AND Qt6_FOUND AND Qt6_VERSION VERSION_GREATER_EQUAL 6.7)
    find_package(Qt6 OPTIONAL_COMPONENTS ShaderTools GuiPrivate Test)
    if (Qt6ShaderTools_FOUND AND TARGET Qt6::GuiPrivate)
        set(INSPECTRUM_3D_SPECTRUM ON)
    endif()
endif()
if (INSPECTRUM_3D_SPECTRUM)
    message(STATUS "3D spectrum panel: enabled (Qt ${Qt6_VERSION})")
else()
    message(STATUS "3D spectrum panel: disabled (needs Qt 6.7 or newer with Qt Shader Tools)")
endif()

include_directories(
    ${FFTW_INCLUDES}
    ${LIQUID_INCLUDES}
)

add_executable(inspectrum ${EXE_ARGS} ${inspectrum_sources})
set_target_properties(inspectrum PROPERTIES
    OUTPUT_NAME inspectrum-mc
    MACOSX_BUNDLE_BUNDLE_NAME "inspectrum-mc"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.roythompson.inspectrum-mc"
    MACOSX_BUNDLE_ICON_FILE "inspectrum-mc.icns"
)

if (APPLE AND BUILD_MACOS_BUNDLE)
    # Keep a directly runnable command-line executable alongside the app
    # bundle. Both artifacts use the same linked binary, so local CLI and GUI
    # launches cannot drift apart.
    add_custom_command(TARGET inspectrum POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:inspectrum>"
            "${CMAKE_CURRENT_BINARY_DIR}/inspectrum-mc"
        COMMENT "Creating standalone inspectrum-mc executable"
    )
endif()

if (Qt6_FOUND)
    target_link_libraries(inspectrum
        Qt6::Core Qt6::Widgets Qt6::Concurrent
        ${FFTW_LIBRARIES}
        ${LIQUID_LIBRARIES}
    )
else()
    target_link_libraries(inspectrum
        Qt5::Core Qt5::Widgets Qt5::Concurrent
        ${FFTW_LIBRARIES}
        ${LIQUID_LIBRARIES}
    )
endif()

set(spectrum3d_shader_files shaders/surface.vert shaders/surface.frag)
if (INSPECTRUM_3D_SPECTRUM)
    target_compile_definitions(inspectrum PRIVATE INSPECTRUM_3D_SPECTRUM)
    target_sources(inspectrum PRIVATE spectrum3dpanel.cpp spectrum3dview.cpp spectrum3doverlay.cpp
        spectrum3daxes.cpp spectrumannotations.cpp
        spectrumsurfacerenderer.cpp spectrumcamera.cpp spectrumlayout.cpp spectrumgrid.cpp spectrumwaterfall.cpp)
    target_link_libraries(inspectrum Qt6::GuiPrivate Threads::Threads)
    qt_add_shaders(inspectrum "spectrum3d_shaders"
        PREFIX "/shaders" BASE shaders GLSL "330" NOHLSL
        FILES ${spectrum3d_shader_files})
endif()

set(INSTALL_DEFAULT_BINDIR "bin" CACHE STRING "Appended to CMAKE_INSTALL_PREFIX")

install(TARGETS inspectrum
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${INSTALL_DEFAULT_BINDIR}
)

add_executable(sigmfcollection_test
    sigmfcollection_test.cpp
    sigmfcollection.cpp
    alignedsamplesource.cpp
    inputsource.cpp
    abstractsamplesource.cpp
    samplesource.cpp
    timelinemagnitude.cpp
)
if (Qt6_FOUND)
    target_link_libraries(sigmfcollection_test Qt6::Core)
else()
    target_link_libraries(sigmfcollection_test Qt5::Core)
endif()
add_test(NAME sigmfcollection_test COMMAND sigmfcollection_test)

add_executable(dockpanels_test dockpanels_test.cpp dockpanels.cpp)
if (Qt6_FOUND)
    target_link_libraries(dockpanels_test Qt6::Widgets)
else()
    target_link_libraries(dockpanels_test Qt5::Widgets)
endif()
add_test(NAME dockpanels_test COMMAND dockpanels_test)
set_tests_properties(dockpanels_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(sigmfnamespace_test sigmfnamespace_test.cpp sigmfnamespace.cpp)
if (Qt6_FOUND)
    target_link_libraries(sigmfnamespace_test Qt6::Core)
else()
    target_link_libraries(sigmfnamespace_test Qt5::Core)
endif()
add_test(NAME sigmfnamespace_test COMMAND sigmfnamespace_test)

add_executable(manualannotations_test
    manualannotations_test.cpp
    sigmfcollection.cpp
    alignedsamplesource.cpp
    inputsource.cpp
    abstractsamplesource.cpp
    samplesource.cpp
)
if (Qt6_FOUND)
    target_link_libraries(manualannotations_test Qt6::Core)
else()
    target_link_libraries(manualannotations_test Qt5::Core)
endif()
add_test(NAME manualannotations_test COMMAND manualannotations_test)

add_executable(annotationdrawing_test
    annotationdrawing_test.cpp
    annotationdialog.cpp
    abstractsamplesource.cpp
    amplitudedemod.cpp
    cursor.cpp
    cursors.cpp
    fft.cpp
    frequencydemod.cpp
    inputsource.cpp
    phasedemod.cpp
    plot.cpp
    plots.cpp
    plotview.cpp
    samplebuffer.cpp
    samplesource.cpp
    spectrogramplot.cpp
    spectrogramcolormap.cpp
    spectrumline.cpp
    threshold.cpp
    traceplot.cpp
    tuner.cpp
    tunertransform.cpp
    util.cpp
)
if (Qt6_FOUND)
    target_link_libraries(annotationdrawing_test Qt6::Core Qt6::Concurrent Qt6::Widgets
        ${FFTW_LIBRARIES} ${LIQUID_LIBRARIES})
else()
    target_link_libraries(annotationdrawing_test Qt5::Core Qt5::Concurrent Qt5::Widgets
        ${FFTW_LIBRARIES} ${LIQUID_LIBRARIES})
endif()
add_test(NAME annotationdrawing_test COMMAND annotationdrawing_test)
set_tests_properties(annotationdrawing_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(plotviewcrosshair_test
    plotviewcrosshair_test.cpp
    abstractsamplesource.cpp
    amplitudedemod.cpp
    cursor.cpp
    cursors.cpp
    fft.cpp
    frequencydemod.cpp
    inputsource.cpp
    phasedemod.cpp
    plot.cpp
    plots.cpp
    plotview.cpp
    samplebuffer.cpp
    samplesource.cpp
    spectrogramplot.cpp
    spectrogramcolormap.cpp
    spectrumline.cpp
    threshold.cpp
    traceplot.cpp
    tuner.cpp
    tunertransform.cpp
    util.cpp
)
if (Qt6_FOUND)
    target_link_libraries(plotviewcrosshair_test Qt6::Core Qt6::Concurrent Qt6::Widgets
        ${FFTW_LIBRARIES} ${LIQUID_LIBRARIES})
else()
    target_link_libraries(plotviewcrosshair_test Qt5::Core Qt5::Concurrent Qt5::Widgets
        ${FFTW_LIBRARIES} ${LIQUID_LIBRARIES})
endif()
add_test(NAME plotviewcrosshair_test COMMAND plotviewcrosshair_test)
set_tests_properties(plotviewcrosshair_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(annotationtimeline_test
    annotationtimeline_test.cpp
    annotationtimeline.cpp
    util.cpp
)
if (Qt6_FOUND)
    target_link_libraries(annotationtimeline_test Qt6::Core Qt6::Widgets)
else()
    target_link_libraries(annotationtimeline_test Qt5::Core Qt5::Widgets)
endif()
add_test(NAME annotationtimeline_test COMMAND annotationtimeline_test)
set_tests_properties(annotationtimeline_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(spectrogramcontrols_test
    spectrogramcontrols_test.cpp
    spectrogramcontrols.cpp
    util.cpp
)
if (Qt6_FOUND)
    target_link_libraries(spectrogramcontrols_test Qt6::Core Qt6::Widgets)
else()
    target_link_libraries(spectrogramcontrols_test Qt5::Core Qt5::Widgets)
endif()
add_test(NAME spectrogramcontrols_test COMMAND spectrogramcontrols_test)
set_tests_properties(spectrogramcontrols_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(metadatapanel_test metadatapanel_test.cpp metadatapanel.cpp)
if (Qt6_FOUND)
    target_link_libraries(metadatapanel_test Qt6::Core Qt6::Widgets)
else()
    target_link_libraries(metadatapanel_test Qt5::Core Qt5::Widgets)
endif()
add_test(NAME metadatapanel_test COMMAND metadatapanel_test)
set_tests_properties(metadatapanel_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(cursors_test cursors_test.cpp cursors.cpp cursor.cpp)
if (Qt6_FOUND)
    target_link_libraries(cursors_test Qt6::Core Qt6::Widgets)
else()
    target_link_libraries(cursors_test Qt5::Core Qt5::Widgets)
endif()
add_test(NAME cursors_test COMMAND cursors_test)
set_tests_properties(cursors_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(periodogram_test periodogram_test.cpp periodogram.cpp fft.cpp
    samplesource.cpp abstractsamplesource.cpp)
if (Qt6_FOUND)
    target_link_libraries(periodogram_test Qt6::Core ${FFTW_LIBRARIES})
else()
    target_link_libraries(periodogram_test Qt5::Core ${FFTW_LIBRARIES})
endif()
add_test(NAME periodogram_test COMMAND periodogram_test)

add_executable(periodogramdensity_test periodogramdensity_test.cpp periodogramdensity.cpp
    spectrogramcolormap.cpp)
if (Qt6_FOUND)
    target_link_libraries(periodogramdensity_test Qt6::Gui)
else()
    target_link_libraries(periodogramdensity_test Qt5::Gui)
endif()
add_test(NAME periodogramdensity_test COMMAND periodogramdensity_test)

add_executable(periodogrampanel_test periodogrampanel_test.cpp periodogrampanel.cpp axisformat.cpp
    periodogram.cpp periodogramdensity.cpp spectrogramcolormap.cpp spectrumline.cpp fft.cpp
    samplesource.cpp abstractsamplesource.cpp)
if (Qt6_FOUND)
    target_link_libraries(periodogrampanel_test Qt6::Core Qt6::Widgets Threads::Threads ${FFTW_LIBRARIES})
else()
    target_link_libraries(periodogrampanel_test Qt5::Core Qt5::Widgets Threads::Threads ${FFTW_LIBRARIES})
endif()
add_test(NAME periodogrampanel_test COMMAND periodogrampanel_test)
set_tests_properties(periodogrampanel_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Create uninstall target
configure_file(
    ${PROJECT_SOURCE_DIR}/cmake/cmake_uninstall.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake
@ONLY)

add_custom_target(uninstall
    ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake
)

add_executable(spectrumline_test spectrumline_test.cpp spectrumline.cpp spectrogramcolormap.cpp
    fft.cpp samplesource.cpp abstractsamplesource.cpp)
if (Qt6_FOUND)
    target_link_libraries(spectrumline_test Qt6::Core Qt6::Gui ${FFTW_LIBRARIES})
else()
    target_link_libraries(spectrumline_test Qt5::Core Qt5::Gui ${FFTW_LIBRARIES})
endif()
add_test(NAME spectrumline_test COMMAND spectrumline_test)

add_executable(spectrumgrid_test spectrumgrid_test.cpp spectrumgrid.cpp spectrumline.cpp
    fft.cpp samplesource.cpp abstractsamplesource.cpp)
if (Qt6_FOUND)
    target_link_libraries(spectrumgrid_test Qt6::Core Threads::Threads ${FFTW_LIBRARIES})
else()
    target_link_libraries(spectrumgrid_test Qt5::Core Threads::Threads ${FFTW_LIBRARIES})
endif()
add_test(NAME spectrumgrid_test COMMAND spectrumgrid_test)

add_executable(spectrumwaterfall_test spectrumwaterfall_test.cpp spectrumwaterfall.cpp spectrumgrid.cpp
    spectrumline.cpp fft.cpp samplesource.cpp abstractsamplesource.cpp)
if (Qt6_FOUND)
    target_link_libraries(spectrumwaterfall_test Qt6::Core Threads::Threads ${FFTW_LIBRARIES})
else()
    target_link_libraries(spectrumwaterfall_test Qt5::Core Threads::Threads ${FFTW_LIBRARIES})
endif()
add_test(NAME spectrumwaterfall_test COMMAND spectrumwaterfall_test)

add_executable(spectrumcamera_test spectrumcamera_test.cpp spectrumcamera.cpp)
if (Qt6_FOUND)
    target_link_libraries(spectrumcamera_test Qt6::Gui)
else()
    target_link_libraries(spectrumcamera_test Qt5::Gui)
endif()
add_test(NAME spectrumcamera_test COMMAND spectrumcamera_test)

add_executable(spectrumlayout_test spectrumlayout_test.cpp spectrumlayout.cpp spectrumcamera.cpp)
if (Qt6_FOUND)
    target_link_libraries(spectrumlayout_test Qt6::Gui)
else()
    target_link_libraries(spectrumlayout_test Qt5::Gui)
endif()
add_test(NAME spectrumlayout_test COMMAND spectrumlayout_test)

if (INSPECTRUM_3D_SPECTRUM)
    add_executable(spectrumsurfacerenderer_test spectrumsurfacerenderer_test.cpp
        spectrumsurfacerenderer.cpp spectrumcamera.cpp spectrumlayout.cpp spectrogramcolormap.cpp)
    target_link_libraries(spectrumsurfacerenderer_test Qt6::Gui Qt6::GuiPrivate)
    qt_add_shaders(spectrumsurfacerenderer_test "spectrum3d_test_shaders"
        PREFIX "/shaders" BASE shaders GLSL "330" NOHLSL
        FILES ${spectrum3d_shader_files})
    add_test(NAME spectrumsurfacerenderer_test COMMAND spectrumsurfacerenderer_test)
    set_tests_properties(spectrumsurfacerenderer_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" SKIP_RETURN_CODE 77)
endif()

if (INSPECTRUM_3D_SPECTRUM AND TARGET Qt6::Test)
    add_executable(spectrum3dpanel_test spectrum3dpanel_test.cpp spectrum3dpanel.cpp
        spectrum3doverlay.cpp spectrum3daxes.cpp spectrumannotations.cpp axisformat.cpp
        spectrum3dview.cpp spectrumsurfacerenderer.cpp spectrumcamera.cpp spectrumlayout.cpp spectrumgrid.cpp
        spectrumwaterfall.cpp spectrumline.cpp spectrogramcolormap.cpp fft.cpp samplesource.cpp abstractsamplesource.cpp)
    target_link_libraries(spectrum3dpanel_test Qt6::Widgets Qt6::Concurrent Qt6::GuiPrivate
        Qt6::Test Threads::Threads ${FFTW_LIBRARIES})
    qt_add_shaders(spectrum3dpanel_test "spectrum3d_panel_test_shaders"
        PREFIX "/shaders" BASE shaders GLSL "330" NOHLSL
        FILES ${spectrum3d_shader_files})
    add_test(NAME spectrum3dpanel_test COMMAND spectrum3dpanel_test)
    set_tests_properties(spectrum3dpanel_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

add_executable(spectrumannotations_test spectrumannotations_test.cpp spectrumannotations.cpp
    spectrum3daxes.cpp axisformat.cpp spectrumlayout.cpp spectrumcamera.cpp)
if (Qt6_FOUND)
    target_link_libraries(spectrumannotations_test Qt6::Gui)
else()
    target_link_libraries(spectrumannotations_test Qt5::Gui)
endif()
add_test(NAME spectrumannotations_test COMMAND spectrumannotations_test)

add_executable(spectrum3daxes_test spectrum3daxes_test.cpp spectrum3daxes.cpp axisformat.cpp
    spectrumcamera.cpp)
if (Qt6_FOUND)
    target_link_libraries(spectrum3daxes_test Qt6::Gui)
else()
    target_link_libraries(spectrum3daxes_test Qt5::Gui)
endif()
add_test(NAME spectrum3daxes_test COMMAND spectrum3daxes_test)
