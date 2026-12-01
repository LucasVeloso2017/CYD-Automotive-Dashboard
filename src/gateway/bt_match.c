#include "bt_match.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>

/* Maiusculas, sem separadores. Trunca: so o comeco do nome e comparado. */
static void normalize(const char *in, char *out, size_t cap)
{
    size_t k = 0;
    for (const char *p = in; *p && k < cap - 1; p++) {
        if (*p == ' ' || *p == '-' || *p == '_') continue;
        out[k++] = (char)toupper((unsigned char)*p);
    }
    out[k] = '\0';
}

static bool is_obd_family(const char *normalized)
{
    return strncmp(normalized, "OBDII", 5) == 0 || strncmp(normalized, "OBD2", 4) == 0;
}

bool bt_name_matches(const char *found, const char *target)
{
    if (!found || !target) return false;
    char f[24], t[24];
    normalize(found, f, sizeof(f));
    normalize(target, t, sizeof(t));
    if (t[0] == '\0') return false;
    if (strncmp(f, t, strlen(t)) == 0) return true;
    return is_obd_family(f) && is_obd_family(t);
}

bool bt_name_is_real(const char *name)
{
    return name && name[0] != '\0' && strncmp(name, "Device ", 7) != 0;
}
