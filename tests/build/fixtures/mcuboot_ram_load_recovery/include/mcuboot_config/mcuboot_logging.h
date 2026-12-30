/* SPDX-License-Identifier: Apache-2.0 */
/* Test only: MCUboot's log is not part of the result. */
#pragma once

#define MCUBOOT_LOG_MODULE_DECLARE(module)
#define MCUBOOT_LOG_MODULE_REGISTER(module)
#define MCUBOOT_LOG_ERR(...) IGNORE(__VA_ARGS__)
#define MCUBOOT_LOG_WRN(...) IGNORE(__VA_ARGS__)
#define MCUBOOT_LOG_INF(...) IGNORE(__VA_ARGS__)
#define MCUBOOT_LOG_DBG(...) IGNORE(__VA_ARGS__)
#define MCUBOOT_LOG_SIM(...) IGNORE(__VA_ARGS__)
