get_filename_component(RX_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(anyps5RxGuestDefault OFF)
if(ANYPS5_IOS OR (NOT APPLE AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$"))
    set(anyps5RxGuestDefault ON)
endif()
option(ANYPS5_RX_GUEST "Build the libraries for games recompiled by rx, whose guest state lives in the rx guest context" ${anyps5RxGuestDefault})
option(ANYPS5_RX_BRIDGES "Generate rx bridges in every library so recompiled games can call them" ${ANYPS5_RX_GUEST})
if(ANYPS5_RX_GUEST)
    if(NOT ANYPS5_RX_BRIDGES)
        message(FATAL_ERROR "ANYPS5_RX_GUEST needs ANYPS5_RX_BRIDGES")
    endif()
    add_compile_definitions(APS5_RX_GUEST)
endif()

set(RX_BRIDGE_CHECK_LIBRARIES "THQGDSCore_Prospero_Release;EOSSDK-PS5-Shipping" CACHE STRING
    "Libraries whose link fails when the library exports a function that rx_bridges.py reports as declared in no header")

function(anyps5_rx_bridge_gate_test target libraryDir testName)
    if(NOT BUILD_TESTING OR WIN32 OR NOT TARGET rx_runtime)
        return()
    endif()
    cmake_parse_arguments(GATE "" "INCLUDE_ROOT" "" ${ARGN})
    if(NOT GATE_INCLUDE_ROOT)
        set(GATE_INCLUDE_ROOT ${RX_ROOT}/core/libs)
    endif()
    set(gateIncludes ${GATE_INCLUDE_ROOT} ${RX_ROOT}/core/libs)
    list(REMOVE_DUPLICATES gateIncludes)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_package(Threads REQUIRED)
    set(gate ${CMAKE_BINARY_DIR}/rx_bridges_gate/${target})
    file(GLOB_RECURSE gateSources CONFIGURE_DEPENDS ${libraryDir}/*.cpp ${libraryDir}/*.cc ${libraryDir}/*.c)
    list(FILTER gateSources EXCLUDE REGEX "/[Tt]ests?/")
    file(GLOB_RECURSE gateHeaders CONFIGURE_DEPENDS ${libraryDir}/*.hpp ${libraryDir}/*.h)
    set(gateListing "${libraryDir}")
    foreach(gateSource IN LISTS gateSources)
        list(APPEND gateListing "${gateSource}")
    endforeach()
    string(JOIN "\n" gateListingText ${gateListing})
    file(GENERATE OUTPUT ${gate}/sources.txt CONTENT "${gateListingText}\n")
    set(gateGenerator ${Python3_EXECUTABLE} ${RX_ROOT}/tools/rx_bridges.py
        --library ${libraryDir}
        --include-root ${GATE_INCLUDE_ROOT}
        --sources ${gate}/sources.txt
        --output ${gate}/Bridges.cpp
        --report ${gate}/report.json
        --names ${gate}/exports.txt)
    set(gateDepends ${RX_ROOT}/tools/rx_bridges.py ${gateSources} ${gateHeaders})
    if(ANYPS5_RX_BRIDGES)
        set(gateProbe ${CMAKE_BINARY_DIR}/rx_bridges/${target}/probe.rsp)
        list(APPEND gateGenerator --probe-command "\"${CMAKE_CXX_COMPILER}\" @${gateProbe}" --work ${gate})
        list(APPEND gateDepends ${gateProbe})
    endif()
    add_custom_command(
        OUTPUT ${gate}/Bridges.cpp ${gate}/exports.txt
        COMMAND ${gateGenerator}
        DEPENDS ${gateDepends}
        COMMENT "Generating rx bridges for the ${testName} gate"
        VERBATIM)
    add_test_executable(rx_bridges_${target}_tests ${gateSources} ${gate}/Bridges.cpp ${RX_ROOT}/tools/rx_bridge_gate.cpp)
    target_include_directories(rx_bridges_${target}_tests PRIVATE ${gateIncludes} ${RX_ROOT}/core/recompiler/include)
    target_compile_features(rx_bridges_${target}_tests PRIVATE cxx_std_20)
    target_compile_options(rx_bridges_${target}_tests PRIVATE -ffp-contract=off)
    target_link_options(rx_bridges_${target}_tests PRIVATE -rdynamic)
    if(COMMAND configure_windows_unwind)
        configure_windows_unwind(rx_bridges_${target}_tests)
    endif()
    target_link_libraries(rx_bridges_${target}_tests PRIVATE rx_runtime Threads::Threads ${CMAKE_DL_LIBS})
    add_test(NAME ${testName} COMMAND rx_bridges_${target}_tests ${gate}/exports.txt ${GATE_UNPARSED_ARGUMENTS})
endfunction()

if(NOT ANYPS5_RX_BRIDGES)
    function(anyps5_rx_bridges target libraryDir)
    endfunction()
    return()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(NOT TARGET rx_runtime)
    set(RX_RUNTIME_SHARED ON CACHE BOOL "" FORCE)
    add_subdirectory(${CMAKE_SOURCE_DIR}/core/recompiler ${CMAKE_BINARY_DIR}/core/recompiler)
endif()

if(APPLE)
    execute_process(COMMAND xcrun --sdk macosx --show-sdk-path OUTPUT_VARIABLE rxProbeSdk OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rxProbeSdkResult)
    if(NOT rxProbeSdkResult EQUAL 0 OR rxProbeSdk STREQUAL "")
        message(FATAL_ERROR "The rx bridge probe needs the macOS SDK (xcrun --sdk macosx --show-sdk-path)")
    endif()
    set(RX_PROBE_FLAGS "-target\nx86_64-apple-macos13.0\n-isysroot\n\"${rxProbeSdk}\"")
else()
    set(RX_PROBE_FLAGS "--target=x86_64-unknown-linux-gnu")
endif()

function(anyps5_rx_bridges target libraryDir)
    set(output ${CMAKE_BINARY_DIR}/rx_bridges/${target})
    file(GLOB_RECURSE inputs CONFIGURE_DEPENDS ${libraryDir}/*.hpp ${libraryDir}/*.h ${libraryDir}/*.cpp)
    set(includes "$<TARGET_PROPERTY:${target},INCLUDE_DIRECTORIES>")
    set(definitions "$<TARGET_PROPERTY:${target},COMPILE_DEFINITIONS>")
    file(GENERATE OUTPUT ${output}/probe.rsp CONTENT
        "-std=c++20\n${RX_PROBE_FLAGS}\n$<$<BOOL:${includes}>:\"-I$<JOIN:${includes},\"\n\"-I>\"\n>$<$<BOOL:${definitions}>:\"-D$<JOIN:${definitions},\"\n\"-D>\"\n>\"-I${CMAKE_SOURCE_DIR}/core/recompiler/include\"\n")
    file(GENERATE OUTPUT ${output}/sources.txt CONTENT
        "$<TARGET_PROPERTY:${target},SOURCE_DIR>\n$<JOIN:$<TARGET_PROPERTY:${target},SOURCES>,\n>\n")
    add_custom_command(
        OUTPUT ${output}/Bridges.cpp ${output}/report.json
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/rx_bridges.py
            --library ${libraryDir}
            --include-root ${CMAKE_SOURCE_DIR}/core/libs
            --probe-command "\"${CMAKE_CXX_COMPILER}\" @${output}/probe.rsp"
            --work ${output}
            --sources ${output}/sources.txt
            --output ${output}/Bridges.cpp
            --report ${output}/report.json
        DEPENDS ${CMAKE_SOURCE_DIR}/tools/rx_bridges.py ${inputs} ${output}/probe.rsp ${output}/sources.txt
        COMMENT "Generating rx bridges for ${target}"
        VERBATIM)
    add_custom_target(${target}_rx_bridges DEPENDS ${output}/Bridges.cpp ${output}/report.json)
    add_dependencies(${target} ${target}_rx_bridges)
    target_sources(${target} PRIVATE ${output}/Bridges.cpp)
    target_link_libraries(${target} PRIVATE rx_runtime)
    get_target_property(rxOwner ${target} SOURCE_DIR)
    if(APPLE AND "${target}" IN_LIST RX_BRIDGE_CHECK_LIBRARIES AND rxOwner STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        anyps5_rx_bridge_check(${target})
    endif()
endfunction()

function(anyps5_rx_bridge_check target)
    if(NOT APPLE)
        return()
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_rx_bridges.py $<TARGET_FILE:${target}> ${CMAKE_BINARY_DIR}/rx_bridges/${target}/report.json
        VERBATIM)
endfunction()
