# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(crux_controller)

target_sources(app PRIVATE src/main.c src/composition.c)
target_link_libraries(app PRIVATE crux::time)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)

# The base image: the controller framework with no application. The module (zephyr/module.yml)
# builds the framework when CONFIG_CRUX_CONTROLLER_FRAMEWORK is on; the image links its interface
# header and adds the route table and the packaged page of web management to its target app.
# Without the framework the image is minimal: the clock check of src/composition.c.
if(CONFIG_CRUX_CONTROLLER_FRAMEWORK)
    target_link_libraries(app PRIVATE controller::framework)
    controller_framework_image()
endif()
