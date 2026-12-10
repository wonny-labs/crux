# SPDX-License-Identifier: Apache-2.0
# The fuzz targets of the update agent's image parser: fuzz_image (a candidate image through
# crux_update_begin() over the Host test composition, with the default core and with the security
# counter check) and fuzz_signature (the DER conversion of the signature entry). Every build links
# each target with replay.c and runs its seed corpus, and fixed mutations of every seed, as a test,
# so the targets build with any compiler. UpdateAgent.fuzz_seeds checks that the committed corpus
# (hexadecimal text in corpus/NAME) is what seeds.c builds from the test data.
#
# With CRUX_HOST_FUZZ, which needs Clang with libFuzzer, each target is also built as
# update_agent_fuzz_NAME with -fsanitize=fuzzer,address,undefined, as the framework's fuzz targets
# are (tests/framework/host/CMakeLists.txt). No CI check runs these yet. To fuzz on Linux:
#   cmake -S . -B build/fuzz -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCRUX_HOST_FUZZ=ON
#   cmake --build build/fuzz --target update_agent_fuzz_image_counter_on
#   mkdir -p build/fuzz/seeds build/fuzz/found
#   for f in tests/update_agent/fuzz/corpus/image/*.hex; do
#       python3 -c 'import sys; sys.stdout.buffer.write(bytes.fromhex(open(sys.argv[1]).read()))' \
#           "$f" > "build/fuzz/seeds/$(basename "$f" .hex)"
#   done
#   build/fuzz/tests/update_agent/fuzz/update_agent_fuzz_image_counter_on -max_total_time=120 \
#       -dict=tests/update_agent/fuzz/image.dict build/fuzz/found build/fuzz/seeds
# New inputs go to build/fuzz/found, never to the committed corpus.
option(CRUX_HOST_FUZZ "Build the fuzz targets with libFuzzer (Clang only)" OFF)
if(CRUX_HOST_FUZZ)
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS -fsanitize=fuzzer)
    set(CMAKE_REQUIRED_LINK_OPTIONS -fsanitize=fuzzer)
    check_c_source_compiles([=[
#include <stddef.h>
#include <stdint.h>
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) { (void)data; (void)size; return 0; }
]=] CRUX_HAVE_LIBFUZZER)
    unset(CMAKE_REQUIRED_FLAGS)
    unset(CMAKE_REQUIRED_LINK_OPTIONS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang" OR NOT CRUX_HAVE_LIBFUZZER)
        message(FATAL_ERROR "CRUX_HOST_FUZZ needs Clang with libFuzzer (-fsanitize=fuzzer); "
                            "${CMAKE_C_COMPILER} has none. On Ubuntu install clang-18 and "
                            "libclang-rt-18-dev, then configure with -DCMAKE_C_COMPILER=clang-18.")
    endif()
endif()

# The sources of each target. The image target compiles the core and the test composition into
# its own executable, so that a libFuzzer build instruments the parser.
set(fuzz_composition ${CRUX_UPDATE_AGENT_CORE_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/../medium.c
    $<TARGET_OBJECTS:crux_image_state_host>)
set(fuzz_sources_image fuzz_image.c fuzz_support.c ${fuzz_composition})
set(fuzz_sources_signature fuzz_signature.c fuzz_support.c ${UPDATE_AGENT_DIR}/src/update_agent_der.c)

function(update_agent_fuzz_target target)
    add_executable(${target} ${ARGN})
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/.. ${UPDATE_AGENT_DIR}/src ${UPDATE_AGENT_IMAGE_STATE_DIR}/src
        ${UPDATE_AGENT_IMAGE_STATE_DIR}/ports/host)
    target_link_libraries(${target} PRIVATE crux_update_agent_api crux_image_state_core)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endfunction()

# name, sources, whether the security counter check is built in
set(update_agent_fuzz_targets "image:image:OFF" "image_counter_on:image:ON" "signature:signature:OFF")
foreach(entry IN LISTS update_agent_fuzz_targets)
    string(REPLACE ":" ";" fields "${entry}")
    list(GET fields 0 name)
    list(GET fields 1 sources)
    list(GET fields 2 counter)
    set(targets update_agent_fuzz_${name}_replay)
    update_agent_fuzz_target(update_agent_fuzz_${name}_replay replay.c ${fuzz_sources_${sources}})
    if(CRUX_HOST_FUZZ)
        update_agent_fuzz_target(update_agent_fuzz_${name} ${fuzz_sources_${sources}})
        target_compile_options(update_agent_fuzz_${name} PRIVATE -g
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
        target_link_options(update_agent_fuzz_${name} PRIVATE -fsanitize=fuzzer,address,undefined)
        list(APPEND targets update_agent_fuzz_${name})
    endif()
    if(counter)
        foreach(target IN LISTS targets)
            target_compile_definitions(${target} PRIVATE CRUX_UPDATE_AGENT_COUNTER=1)
        endforeach()
    endif()
    file(GLOB seeds CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/corpus/${sources}/*.hex)
    add_test(NAME UpdateAgent.fuzz_${name} COMMAND update_agent_fuzz_${name}_replay --mutate ${seeds})
    set_tests_properties(UpdateAgent.fuzz_${name} PROPERTIES TIMEOUT 300)
endforeach()

update_agent_fuzz_target(update_agent_fuzz_seeds seeds.c fuzz_support.c ${fuzz_composition})
add_test(NAME UpdateAgent.fuzz_seeds COMMAND update_agent_fuzz_seeds check
    ${CMAKE_CURRENT_SOURCE_DIR}/corpus/image ${CMAKE_CURRENT_SOURCE_DIR}/corpus/signature)
set_tests_properties(UpdateAgent.fuzz_seeds PROPERTIES TIMEOUT 20)
