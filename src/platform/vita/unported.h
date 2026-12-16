/* What the Vita build has not ported yet (cmake/vita-port.cmake): the call names the subsystem and the function, and the process ends there. */
#ifndef P4PC_VITA_UNPORTED_H
#define P4PC_VITA_UNPORTED_H

__attribute__((noreturn)) void p4_vita_unported(const char *subsystem, const char *function);

#endif
