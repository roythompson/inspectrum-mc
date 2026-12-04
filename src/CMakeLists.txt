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
    main.cpp
    fft.cpp
    frequencydemod.cpp
    mainwindow.cpp
    metadatapanel.cpp
    inputsource.cpp
    periodogram.cpp
    periodogrampanel.cpp
    phasedemod.cpp
    plot.cpp
    plots.cpp
    plotview.cpp
    samplebuffer.cpp
    samplesource.cpp
    sigmfcollection.cpp
    spectrogramcontrols.cpp
    spectrogramplot.cpp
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

add_executable(periodogrampanel_test periodogrampanel_test.cpp periodogrampanel.cpp
    periodogram.cpp fft.cpp samplesource.cpp abstractsamplesource.cpp)
if (Qt6_FOUND)
    target_link_libraries(periodogrampanel_test Qt6::Core Qt6::Widgets ${FFTW_LIBRARIES})
else()
    target_link_libraries(periodogrampanel_test Qt5::Core Qt5::Widgets ${FFTW_LIBRARIES})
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
