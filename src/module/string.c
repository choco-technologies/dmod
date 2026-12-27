/**
 * @file string.c
 * @brief Minimal string.h function implementations for DMOD modules
 * 
 * This file provides basic string manipulation functions to avoid
 * GCC's built-in function replacements that cause linking issues
 * in modules built with -nostdlib.
 */

#include <stddef.h>
#include <stdint.h>
#pragma GCC push_options
#pragma GCC optimize ("no-tree-loop-distribute-patterns")

/*
 * The copies and fills move words once the pointers are aligned (four at a time): byte loops made every memcpy of a module,
 * a frame of a display among them, several times slower than the memory. Source and destination that are not aligned alike
 * are copied by bytes.
 */
typedef uint32_t __attribute__((__may_alias__)) word_t;

#define WORD_BYTES      sizeof(word_t)
#define BLOCK_BYTES     (4U * WORD_BYTES)

static void copy_forward(unsigned char *d, const unsigned char *s, size_t n)
{
    if ((((uintptr_t)d ^ (uintptr_t)s) & (WORD_BYTES - 1U)) == 0U)
    {
        for (; n != 0U && ((uintptr_t)d & (WORD_BYTES - 1U)) != 0U; n--)
            *d++ = *s++;
        word_t *to = (word_t *)d;
        const word_t *from = (const word_t *)s;
        for (; n >= BLOCK_BYTES; n -= BLOCK_BYTES, to += 4, from += 4)
        {
            word_t a = from[0], b = from[1], c = from[2], e = from[3];
            to[0] = a;
            to[1] = b;
            to[2] = c;
            to[3] = e;
        }
        for (; n >= WORD_BYTES; n -= WORD_BYTES)
            *to++ = *from++;
        d = (unsigned char *)to;
        s = (const unsigned char *)from;
    }
    while (n--)
        *d++ = *s++;
}

/* from the end: d and s point behind the last byte */
static void copy_backward(unsigned char *d, const unsigned char *s, size_t n)
{
    if ((((uintptr_t)d ^ (uintptr_t)s) & (WORD_BYTES - 1U)) == 0U)
    {
        for (; n != 0U && ((uintptr_t)d & (WORD_BYTES - 1U)) != 0U; n--)
            *--d = *--s;
        word_t *to = (word_t *)d;
        const word_t *from = (const word_t *)s;
        for (; n >= WORD_BYTES; n -= WORD_BYTES)
            *--to = *--from;
        d = (unsigned char *)to;
        s = (const unsigned char *)from;
    }
    while (n--)
        *--d = *--s;
}

/**
 * @brief Set memory to a specified value
 */
void *memset(void *s, int c, size_t n)
{
    unsigned char *p = (unsigned char *)s;
    unsigned char value = (unsigned char)c;

    for (; n != 0U && ((uintptr_t)p & (WORD_BYTES - 1U)) != 0U; n--)
        *p++ = value;
    word_t *w = (word_t *)p;
    word_t pattern = (word_t)value * 0x01010101U;
    for (; n >= BLOCK_BYTES; n -= BLOCK_BYTES, w += 4)
    {
        w[0] = pattern;
        w[1] = pattern;
        w[2] = pattern;
        w[3] = pattern;
    }
    for (; n >= WORD_BYTES; n -= WORD_BYTES)
        *w++ = pattern;
    p = (unsigned char *)w;
    while (n--)
        *p++ = value;

    return s;
}

/**
 * @brief Copy memory area
 * @note This function does not handle overlapping memory regions. Use memmove() for that.
 */
void *memcpy(void *dest, const void *src, size_t n)
{
    copy_forward((unsigned char *)dest, (const unsigned char *)src, n);
    return dest;
}

/**
 * @brief Compare memory areas as unsigned bytes
 */
int memcmp(const void *s1, const void *s2, size_t n)
{
    const unsigned char *p1 = (const unsigned char *)s1;
    const unsigned char *p2 = (const unsigned char *)s2;

    while (n--)
    {
        if (*p1 != *p2)
        {
            return *p1 - *p2;
        }
        p1++;
        p2++;
    }

    return 0;
}

/**
 * @brief Move memory area (handles overlapping regions)
 */
void *memmove(void *dest, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    if (d < s)
        copy_forward(d, s, n);
    else if (d > s)
        copy_backward(d + n, s + n, n);

    return dest;
}

/**
 * @brief Calculate the length of a string
 */
size_t strlen(const char *s)
{
    size_t len = 0;
    
    while (*s++)
    {
        len++;
    }
    
    return len;
}

/**
 * @brief Copy a string
 */
char *strcpy(char *dest, const char *src)
{
    char *ret = dest;
    
    while ((*dest++ = *src++))
    {
        /* Copy until null terminator */
    }
    
    return ret;
}

/**
 * @brief Copy at most n bytes of a string
 */
char *strncpy(char *dest, const char *src, size_t n)
{
    char *ret = dest;
    
    while (n > 0 && *src)
    {
        *dest++ = *src++;
        n--;
    }
    
    /* Pad with zeros if necessary */
    while (n > 0)
    {
        *dest++ = '\0';
        n--;
    }
    
    return ret;
}

/**
 * @brief Compare two strings
 */
int strcmp(const char *s1, const char *s2)
{
    while (*s1 && (*s1 == *s2))
    {
        s1++;
        s2++;
    }
    
    return *(unsigned char *)s1 - *(unsigned char *)s2;
}

/**
 * @brief Compare at most n bytes of two strings
 */
int strncmp(const char *s1, const char *s2, size_t n)
{
    if (n == 0)
    {
        return 0;
    }
    
    while (n > 1 && *s1 && (*s1 == *s2))
    {
        s1++;
        s2++;
        n--;
    }
    
    return *(unsigned char *)s1 - *(unsigned char *)s2;
}

/**
 * @brief Concatenate two strings
 */
char *strcat(char *dest, const char *src)
{
    char *ret = dest;
    
    /* Find end of dest */
    while (*dest)
    {
        dest++;
    }
    
    /* Copy src */
    while ((*dest++ = *src++))
    {
        /* Copy until null terminator */
    }
    
    return ret;
}

/**
 * @brief Concatenate at most n bytes from src to dest
 */
char *strncat(char *dest, const char *src, size_t n)
{
    char *ret = dest;
    
    /* Find end of dest */
    while (*dest)
    {
        dest++;
    }
    
    /* Copy at most n bytes from src */
    while (n > 0 && *src)
    {
        *dest++ = *src++;
        n--;
    }
    
    /* Null terminate */
    *dest = '\0';
    
    return ret;
}

/**
 * @brief Locate character in string
 */
char *strchr(const char *s, int c)
{
    while (*s)
    {
        if (*s == (char)c)
        {
            return (char *)s;
        }
        s++;
    }
    
    /* Check for null terminator match */
    if ((char)c == '\0')
    {
        return (char *)s;
    }
    
    return NULL;
}

/**
 * @brief Locate last occurrence of character in string
 */
char *strrchr(const char *s, int c)
{
    const char *last = NULL;
    
    while (*s)
    {
        if (*s == (char)c)
        {
            last = s;
        }
        s++;
    }
    
    /* Check for null terminator match */
    if ((char)c == '\0')
    {
        return (char *)s;
    }
    
    return (char *)last;
}

/**
 * @brief Checked version of memcpy
 * @note GCC replaces memcpy with __memcpy_chk when destination size is known
 * @param dest Destination buffer
 * @param src Source buffer
 * @param n Number of bytes to copy
 * @param destlen Size of destination buffer (for overflow checking)
 * @return Pointer to dest
 */
void *__memcpy_chk(void *dest, const void *src, size_t n, size_t destlen)
{
    /* In a full implementation, we would check: if (n > destlen) abort() */
    /* For embedded systems without abort, we just call the regular function */
    (void)destlen; /* Suppress unused parameter warning */
    return memcpy(dest, src, n);
}

/**
 * @brief Checked version of memmove
 * @note GCC replaces memmove with __memmove_chk when destination size is known
 */
void *__memmove_chk(void *dest, const void *src, size_t n, size_t destlen)
{
    (void)destlen;
    return memmove(dest, src, n);
}

/**
 * @brief Checked version of memset
 * @note GCC replaces memset with __memset_chk when destination size is known
 */
void *__memset_chk(void *s, int c, size_t n, size_t slen)
{
    (void)slen;
    return memset(s, c, n);
}

/**
 * @brief Checked version of strncpy
 * @note GCC replaces strncpy with __strncpy_chk when destination size is known
 * @param dest Destination buffer
 * @param src Source string
 * @param n Maximum number of bytes to copy
 * @param destlen Size of destination buffer (for overflow checking)
 * @return Pointer to dest
 */
char *__strncpy_chk(char *dest, const char *src, size_t n, size_t destlen)
{
    /* In a full implementation, we would check: if (n > destlen) abort() */
    /* For embedded systems without abort, we just call the regular function */
    (void)destlen; /* Suppress unused parameter warning */
    return strncpy(dest, src, n);
}

/**
 * @brief Checked version of strncat
 * @note GCC replaces strncat with __strncat_chk when destination size is known
 */
char *__strncat_chk(char *dest, const char *src, size_t n, size_t destlen)
{
    (void)destlen;
    return strncat(dest, src, n);
}

/**
 * @brief Checked version of strcpy
 * @note GCC replaces strcpy with __strcpy_chk when destination size is known
 */
char *__strcpy_chk(char *dest, const char *src, size_t destlen)
{
    (void)destlen;
    return strcpy(dest, src);
}

/**
 * @brief Checked version of strcat
 * @note GCC replaces strcat with __strcat_chk when destination size is known
 */
char *__strcat_chk(char *dest, const char *src, size_t destlen)
{
    (void)destlen;
    return strcat(dest, src);
}

#pragma GCC pop_options