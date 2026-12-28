/* No <unistd.h> on purpose: the crux::sockets usage target supplies the standard declaration
 * under the narrow POSIX options. The call is compiled only; the hostname
 * facility is not qualified (docs/networking-contract.md). */
#include <stddef.h>

int networking_hostname_probe(char *name, size_t length);

int networking_hostname_probe(char *name, size_t length)
{
    return gethostname(name, length);
}
