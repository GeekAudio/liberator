/*
 * a2x_efi.h - UEFI types, status codes and the x64 runtime-call frame.
 *
 * Source: UEFI Specification 2.10 (section 4.2 table header, 8 runtime
 * services, 2.3.4 x64 calling convention). Pure C, no kernel headers, so the
 * same file builds into the kexts and into the userspace selftests.
 */
#ifndef A2X_EFI_H
#define A2X_EFI_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
	uint32_t d1;
	uint16_t d2;
	uint16_t d3;
	uint8_t  d4[8];
} a2x_guid;                              /* EFI_GUID, mixed-endian layout */

#define A2X_ERR 0x8000000000000000ULL    /* EFI_STATUS high (error) bit */
#define A2X_EFI_SUCCESS             0ULL
#define A2X_EFI_LOAD_ERROR          (A2X_ERR | 1)
#define A2X_EFI_INVALID_PARAMETER   (A2X_ERR | 2)
#define A2X_EFI_UNSUPPORTED         (A2X_ERR | 3)
#define A2X_EFI_BAD_BUFFER_SIZE     (A2X_ERR | 4)
#define A2X_EFI_BUFFER_TOO_SMALL    (A2X_ERR | 5)
#define A2X_EFI_NOT_READY           (A2X_ERR | 6)
#define A2X_EFI_DEVICE_ERROR        (A2X_ERR | 7)
#define A2X_EFI_WRITE_PROTECTED     (A2X_ERR | 8)
#define A2X_EFI_OUT_OF_RESOURCES    (A2X_ERR | 9)
#define A2X_EFI_NOT_FOUND           (A2X_ERR | 14)
#define A2X_EFI_SECURITY_VIOLATION  (A2X_ERR | 26)

/* variable attributes, UEFI 8.2 */
#define A2X_VAR_NV  0x00000001u
#define A2X_VAR_BS  0x00000002u
#define A2X_VAR_RT  0x00000004u
#define A2X_VAR_DEFAULT (A2X_VAR_NV | A2X_VAR_BS | A2X_VAR_RT)

/* table header, UEFI 4.2.1 (24 bytes) */
typedef struct {
	uint64_t signature;
	uint32_t revision;
	uint32_t header_size;
	uint32_t crc32;
	uint32_t reserved;
} a2x_efi_hdr;

#define A2X_EFI_SYSTEM_TABLE_SIG  0x5453595320494249ULL  /* "IBI SYST" */
#define A2X_EFI_RUNTIME_SIG       0x56524553544e5552ULL  /* "RUNTSERV" */

/* EFI_RUNTIME_SERVICES slot offsets, UEFI 4.5.1 (x64: 8-byte pointers) */
#define A2X_RT_OFF_GETTIME            24
#define A2X_RT_OFF_SETTIME            32
#define A2X_RT_OFF_GETVARIABLE        72
#define A2X_RT_OFF_GETNEXTVARNAME     80
#define A2X_RT_OFF_SETVARIABLE        88
#define A2X_RT_OFF_RESETSYSTEM       104
#define A2X_RT_OFF_QUERYVARINFO      128
/* EFI 1.10 ends at ResetSystem (24 + 11 * 8 = 112): Apple's Mac firmware reports that revision; UEFI 2.x adds
 * UpdateCapsule, QueryCapsuleCapabilities and QueryVariableInfo (136). Variables need only the EFI 1.10 services. */
#define A2X_RT_MIN_SIZE              112
#define A2X_RT_UEFI2_SIZE            136

/*
 * Register/stack frame for a Microsoft-x64 call (UEFI 2.3.4): args 1..4 in
 * rcx, rdx, r8, r9; the caller reserves 32 bytes of shadow space; args 5.. sit
 * above it, 8 bytes each. The kernel trampoline copies stack[] to the callee
 * stack verbatim and needs a 16-byte multiple.
 */
#define A2X_FRAME_MAXARGS 8
typedef struct {
	uint64_t rcx, rdx, r8, r9, rax;      /* same order as the kernel struct */
	uint64_t stack[4 + A2X_FRAME_MAXARGS - 4 + 2]; /* shadow(4) + extra args + pad */
	size_t   stack_size;                 /* bytes, multiple of 16 */
} a2x_efi_frame;

/* returns 0, or -1 if argc is out of range */
static inline int
a2x_efi_frame_build(a2x_efi_frame *f, const uint64_t *args, unsigned argc)
{
	unsigned i;
	if (!f || argc > A2X_FRAME_MAXARGS || (argc && !args)) {
		return -1;
	}
	f->rcx = argc > 0 ? args[0] : 0;
	f->rdx = argc > 1 ? args[1] : 0;
	f->r8  = argc > 2 ? args[2] : 0;
	f->r9  = argc > 3 ? args[3] : 0;
	f->rax = 0;
	for (i = 0; i < sizeof(f->stack) / sizeof(f->stack[0]); i++) {
		f->stack[i] = 0;
	}
	for (i = 4; i < argc; i++) {
		f->stack[i] = args[i];           /* slot i = shadow (0..3) then arg5.. */
	}
	/* shadow space (32) + stack args, rounded up to 16 */
	{
		size_t words = 4 + (argc > 4 ? argc - 4 : 0);
		size_t bytes = words * 8;
		f->stack_size = (bytes + 15) & ~(size_t)15;
	}
	return 0;
}

#endif /* A2X_EFI_H */
