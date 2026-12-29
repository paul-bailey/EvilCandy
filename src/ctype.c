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

bool evc_isalnum(unsigned long c) { return c < 128 && isalnum(c); }
bool evc_isalpha(unsigned long c) { return c < 128 && isalpha(c); }
bool evc_isdigit(unsigned long c) { return c < 128 && isdigit(c); }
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
