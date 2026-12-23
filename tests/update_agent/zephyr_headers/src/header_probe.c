/* SPDX-License-Identifier: Apache-2.0 */
/*
 * Compiled once for each Zephyr target of the image state contract and the update agent, with only
 * the include directories that the target exports (CMakeLists.txt). The public headers must be
 * reachable. MCUboot's bootutil headers and the private headers of the two components must not:
 * each stays with the provider that includes it.
 */
#include <crux/image_state.h>
#if defined(PROBE_UPDATE_AGENT)
#include <crux/update_agent.h>
#endif

/* MCUboot's bootutil headers. */
#if __has_include(<bootutil/bootutil_public.h>)
#error "bootutil/bootutil_public.h is reachable"
#endif
#if __has_include(<bootutil/image.h>)
#error "bootutil/image.h is reachable"
#endif
#if __has_include(<bootutil/boot_status.h>)
#error "bootutil/boot_status.h is reachable"
#endif

/* The private headers of the image state contract. */
#if __has_include(<image_state_port.h>)
#error "image_state_port.h is reachable"
#endif
#if __has_include(<image_state_host.h>)
#error "image_state_host.h is reachable"
#endif

/* The private headers of the update agent, and its Zephyr composition header. */
#if __has_include(<update_agent_port.h>)
#error "update_agent_port.h is reachable"
#endif
#if __has_include(<update_agent_image.h>)
#error "update_agent_image.h is reachable"
#endif
#if __has_include(<update_agent_record_codec.h>)
#error "update_agent_record_codec.h is reachable"
#endif
#if __has_include(<update_agent_der.h>)
#error "update_agent_der.h is reachable"
#endif
#if __has_include(<update_agent_keys.h>)
#error "update_agent_keys.h is reachable"
#endif
#if __has_include(<update_agent_zephyr.h>)
#error "update_agent_zephyr.h is reachable"
#endif
/* The key port is public, but only through its own target (src/key_port_probe.c). */
#if __has_include(<crux/update_agent_key_port.h>)
#error "crux/update_agent_key_port.h is reachable without crux::update_agent_key_port"
#endif

/* The probe uses a public definition, so that the public header is needed and not only found. */
int header_probe_slots(void);
int header_probe_slots(void)
{
    return (int)CRUX_IMAGE_SLOT_COUNT;
}
