/* The owner decisions the mod API spike assumes (<work>/modapi1/DESIGN.md "Owner decisions"; docs/p3/MODAPI.md "Assumptions").
 * Each is ONE constant so that it can be reversed in one place. None of them is an owner decision yet: these are the
 * recommended defaults of the design review. */
#ifndef P3MOD_POLICY_H
#define P3MOD_POLICY_H

/* 1. Strict hard off. With no package named outside the game (P4PC_MODS_PACKAGE: a launcher, the command line or a profile),
 *    the port is the retail-identical port: no file is read, no row is added to Config, no callback runs, nothing is allocated.
 *    There is no permanent MODS row. 0 would allow a management row in Config (not implemented). */
#define P3MOD_HARD_OFF_STRICT 1

/* 2. Linked, reviewed native providers only: every provider is compiled into the executable (p3mod_registry.c).
 *    There is no code path that loads a library; this constant documents it (0 is not implemented). */
#define P3MOD_LINKED_PROVIDERS_ONLY 1

/* 3. Separate managed save slots (a mod never writes into the retail slots). ABI 0 has no save participant at all; the
 *    constant is here so the first save step starts from the decision. */
#define P3MOD_SEPARATE_MANAGED_SLOTS 1

/* 4. A small stable catalog, no general raw interface: a provider sees only the typed contexts of abi0.h. */
#define P3MOD_NO_RAW_INTERFACE 1

/* What a REFUSED package does (wrong digest, unknown provider, a claim the build cannot grant):
 *    0 = log the reason and run hard off (the retail-identical port); 1 = log and exit with status 3. */
#define P3MOD_REFUSAL_EXITS 0

/* What a provider ERROR (or an invalid ACCEPT) does: 0 = the original runs, the decision is withdrawn from the provider for
 *    the rest of the process and the reason is logged; 1 = log and exit with status 4 (a controlled stop). */
#define P3MOD_ERROR_EXITS 0

/* bounds */
#define P3MOD_PACKAGE_MAX 4096         /* bytes of a package text */
#define P3MOD_SETTINGS_MAX 8           /* Config rows of one provider */
#endif
