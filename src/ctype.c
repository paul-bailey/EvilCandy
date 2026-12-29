/*
 * Placeholders until I can auto-generate this file from UnicodeData.txt
 * Thus far most only manage ASCII chars.
 */
#include <evilcandy/evc_ctype.h>
#include <ctype.h>

/*
 * Only the non-ASCII whitespace
 * Source of information: <https://www.unicode.org/Public/17.0.0/ucd/PropList.txt>
 */
static const long whitespaces[] = {
        0x85,   /* <control-0085> */
        0xA0,   /* NO-BREAK SPACE */
        0x1680, /* OGHAM SPACE MARK */
        /* EN QUAD...HAIR SPACE */
        0x2000, 0x2001, 0x2002, 0x2003, 0x2004, 0x2005, 0x2006, 0x2007, 0x2008, 0x2009, 0x200A,
        0x2028, /* LINE SEPARATOR */
        0x2029, /* PARAGRAPH SEPARATOR */
        0x202F, /* NARROW NO-BREAK SPACE */
        0x205F, /* MEDIUM MATHEMATICAL SPACE */
        0x3000, /* IDEOGRAPHIC SPACE */
        -1,
};

/*
 * Starting points of DIGIT ZERO to DIGIT NINE contiguous Unicode points
 * Sources of information:
 * <https://www.unicode.org/Public/17.0.0/ucd/extracted/DerivedNumericType.txt>
 * <https://www.unicode.org/Public/17.0.0/ucd/extracted/DerivedNumericValues.txt>
 */
static const unsigned long decimals[] = {
        0x0030, 0x0660, 0x06F0, 0x07C0, 0x0966, 0x09E6,
        0x0A66, 0x0AE6, 0x0B66, 0x0BE6, 0x0C66, 0x0CE6,
        0x0D66, 0x0DE6, 0x0E50, 0x0ED0, 0x0F20, 0x1040,
        0x1090, 0x17E0, 0x1810, 0x1946, 0x19D0, 0x1A80,
        0x1A90, 0x1B50, 0x1BB0, 0x1C40, 0x1C50, 0xA620,
        0xA8D0, 0xA900, 0xA9D0, 0xA9F0, 0xAA50, 0xABF0,
        0xFF10, 0x104A0, 0x10D30, 0x10D40, 0x11066, 0x110F0,
        0x11136, 0x111D0, 0x112F0, 0x11450, 0x114D0, 0x11650,
        0x116C0, 0x116D0, 0x116DA, 0x11730, 0x118E0, 0x11950, 0x11BF0,
        0x11C50, 0x11D50, 0x11DA0, 0x11DE0, 0x11F50, 0x16130,
        0x16A60, 0x16AC0, 0x16B50, 0x16D70, 0x1CCF0, 0x1D7CE,
        0x1D7D8, 0x1D7E2, 0x1D7EC, 0x1D7F6,
        0x1E140, 0x1E2F0, 0x1E4F0, 0x1E5F1, 0x1E950, 0x1FBF0,
};


#define N_DECIMAL (sizeof(decimals) / sizeof(decimals[0]))

/*
 * Return the highest value of decimals[] that is lower than @point,
 * whether @point is within range or not.  If point is lower than
 * the lowest value, return -1.
 */
static long
nearest_lower_decimal(unsigned long point)
{
        /* Binary search.  Hey!  I ain't judgin yoo! */
        size_t low = 0, high = N_DECIMAL - 1;
        long ret = -1;
        while (low <= high) {
                size_t mid = low + (high - low) / 2;
                if (decimals[mid] == point) {
                        return decimals[mid];
                } else if (decimals[mid] < point) {
                        ret = decimals[mid];
                        low = mid + 1;
                } else {
                        high = mid - 1;
                }
        }
        return ret;
}

static int
unicode_to_decimal(unsigned long point)
{
        long zeropt = nearest_lower_decimal(point);
        if (zeropt < 0 || zeropt + 9 < point)
                return -1;
        return (int)(point - zeropt);
}

bool evc_isalnum(unsigned long c) { return c < 128 && isalnum(c); }
bool evc_isalpha(unsigned long c) { return c < 128 && isalpha(c); }
bool
evc_isdigit(unsigned long c)
{
        if (c < 128)
                return isdigit(c);
        return unicode_to_decimal(c) >= 0;
}
bool evc_isprint(unsigned long c) { return c < 128 && isprint(c); }
bool
evc_isspace(unsigned long c)
{
        const long *v;
        if (c < 128)
                return isspace(c);
        /* XXX: Is there a quicker way short of using a set or hash table? */
        for (v = whitespaces; *v != -1L; v++) {
                if (*v == c)
                        return true;
        }
        return false;
}
bool evc_isupper(unsigned long c) { return c < 128 && isupper(c); }
bool evc_islower(unsigned long c) { return c < 128 && islower(c); }
bool evc_isgraph(unsigned long c) { return c < 128 && isgraph(c); }

unsigned long
evc_toupper(unsigned long c)
{
        return c < 128 ? toupper(c) : c;
}

unsigned long
evc_tolower(unsigned long c)
{
        return c < 128 ? tolower(c) : c;
}

/*
 * Convert a Unicode decimal number to ASCII '0' to '9'.
 * If c is not decimal, return c unchanged.
 */
unsigned long
evc_digit_toascii(unsigned long c)
{
        if (c < 128)
                return c;

        int dig = unicode_to_decimal(c);
        return dig < 0 ? c : dig + '0';
}
