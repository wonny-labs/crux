/* Assembly source in a target that links crux::sockets: the forced C declarations of the usage
 * target must not reach the assembler (issue #636). */
.text
.globl networking_assembly_probe
networking_assembly_probe:
.section .note.GNU-stack,"",%progbits
