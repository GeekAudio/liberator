/* The Linux ACPI calls nouveau's nvkm code makes (nvkm gsp/disp r535.c), on top of xkpi's ACPICA. UNVERIFIED: first compile is the
 * link census run; the ACPICA header path follows xkpi's other users. */
#include <linux/types.h>
#include <linux/acpi.h>
#include <stdarg.h>

bool acpi_has_method(void *handle, const char *name)
{
	ACPI_HANDLE out;
	return ACPI_SUCCESS(AcpiGetHandle((ACPI_HANDLE)handle, (char *)name, &out));
}

/* acpi_handle_info(): a printf prefixed with "ACPI: " (Linux adds the handle's path). xkpi's ACPICA has no AcpiOsPrintf, so this
 * formats into a buffer and prints it through the kernel printf. */
void nmx_acpi_handle_info(void *handle, const char *fmt, ...)
{
	char line[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	printf("ACPI: %s", line);
}

u32 acpi_evaluate_integer(void *handle, char *pathname, void *args, unsigned long long *data)
{
	ACPI_OBJECT obj;
	ACPI_BUFFER buf = { sizeof(obj), &obj };
	ACPI_STATUS st = AcpiEvaluateObject((ACPI_HANDLE)handle, pathname, (ACPI_OBJECT_LIST *)args, &buf);
	if (ACPI_FAILURE(st))
		return st;
	if (obj.Type != ACPI_TYPE_INTEGER)
		return AE_BAD_DATA;
	*data = obj.Integer.Value;
	return AE_OK;
}

/* xkpi's ACPICA build has no AcpiGetNextObject (the namespace walk). The caller, nvkm gsp r535.c, looks for a child device that
 * carries optional _DSM data; "nothing found" is the answer a desktop without that data gives, so it is AE_NOT_FOUND. */
u32 acpi_get_next_object(u32 type, void *parent, void *child, void **next)
{
	*next = NULL;
	return AE_NOT_FOUND;
}
