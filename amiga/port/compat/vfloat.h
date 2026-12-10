/* vfloat: the gameplay "float".
 *  - VVV_VFLOAT_FLOAT defined : plain float (host reference build)
 *  - otherwise               : 16.16 fixed point, no soft-float calls.
 * Design notes:
 *  - float/double literals fold at compile time (constexpr ctor); a float
 *    VARIABLE converted at run time would pull in soft-float, so avoid it.
 *  - multiplication uses 16x16->32 partial products (mulu.w/muls.w on a
 *    68000), never a 64-bit multiply (no libgcc __muldi3).
 *  - division uses a 16-step restoring loop after a 32-bit integer divide.
 *  - int conversion truncates toward zero like a C float->int cast.
 */
#ifndef VVV_VFLOAT_H
#define VVV_VFLOAT_H

#ifdef VVV_VFLOAT_FLOAT
typedef float vfloat;
static inline __attribute__((always_inline)) float vf_frac16(unsigned r) { return (float)r / 65536.0f; }
static inline __attribute__((always_inline)) float vf_abs(float a) { return a < 0 ? -a : a; }
static inline __attribute__((always_inline)) float vf_ceil(float a) { int i = (int)a; return (a > (float)i) ? (float)(i + 1) : (float)i; }
static inline __attribute__((always_inline)) float vf_floor(float a) { int i = (int)a; return (a < (float)i) ? (float)(i - 1) : (float)i; }
#else

#include <stdint.h>

#ifndef VF_TOL
#define VF_TOL 16 /* raw units (1/65536) */
#endif
class vfloat
{
public:
    int32_t v; /* raw 16.16 */

    constexpr vfloat() : v(0) {}
    constexpr vfloat(int i) : v((int32_t)((uint32_t)i << 16)) {}
    constexpr vfloat(unsigned int i) : v((int32_t)(i << 16)) {}
    constexpr vfloat(long i) : v((int32_t)((uint32_t)i << 16)) {}
    __attribute__((always_inline)) constexpr vfloat(float f) : v((int32_t)(f * 65536.0f + (f < 0 ? -0.5f : 0.5f))) {} /* round to nearest: float literals such as 1.1f are slightly ABOVE the decimal; truncating would flip equality tests that float resolves upward */
    __attribute__((always_inline)) constexpr vfloat(double f) : v((int32_t)(f * 65536.0 + (f < 0 ? -0.5 : 0.5))) {}

    static constexpr vfloat raw(int32_t r) { vfloat x; x.v = r; return x; }

    /* truncates toward zero, like (int)float */
    /* Truncation toward zero, but values within VF_TOL of the next integer snap to it:
     * the original float code does decimal arithmetic (3 - 1.1 - 1 - 1 ...) whose float
     * rounding noise (~1e-7) lands exactly on integers; our 16.16 constants carry ~1e-5
     * error and would fall just below. */
    constexpr operator int() const { return v < 0 ? -((-v + VF_TOL) >> 16) : ((v + VF_TOL) >> 16); }
    constexpr explicit operator bool() const { return v != 0; }
    constexpr explicit operator unsigned int() const { return (unsigned int)(int)(*this); }
    constexpr explicit operator long() const { return (int)(*this); }
    constexpr explicit operator short() const { return (short)(int)(*this); }
    constexpr explicit operator unsigned char() const { return (unsigned char)(int)(*this); }
    /* NOTE: deliberately no conversion to float/double. */

    constexpr vfloat operator-() const { return raw(-v); }
    constexpr vfloat operator+() const { return *this; }

    vfloat& operator+=(vfloat o) { v += o.v; return *this; }
    vfloat& operator-=(vfloat o) { v -= o.v; return *this; }
    vfloat& operator*=(vfloat o) { *this = *this * o; return *this; }
    vfloat& operator/=(vfloat o) { *this = *this / o; return *this; }
    vfloat& operator++() { v += 0x10000; return *this; }
    vfloat& operator--() { v -= 0x10000; return *this; }
    vfloat operator++(int) { vfloat t = *this; v += 0x10000; return t; }
    vfloat operator--(int) { vfloat t = *this; v -= 0x10000; return t; }

    static inline __attribute__((always_inline)) int32_t mul(int32_t a, int32_t b)
    {
        bool neg = false;
        uint32_t ua, ub;
        if (a < 0) { ua = (uint32_t)-a; neg = !neg; } else ua = (uint32_t)a;
        if (b < 0) { ub = (uint32_t)-b; neg = !neg; } else ub = (uint32_t)b;
        uint16_t ah = (uint16_t)(ua >> 16), al = (uint16_t)ua;
        uint16_t bh = (uint16_t)(ub >> 16), bl = (uint16_t)ub;
        uint32_t r = ((uint32_t)ah * bh << 16) + (uint32_t)ah * bl + (uint32_t)al * bh
                   + (((uint32_t)al * bl) >> 16);
        return neg ? -(int32_t)r : (int32_t)r;
    }

    static inline __attribute__((always_inline)) int32_t div(int32_t a, int32_t b)
    {
        if (b == 0) return a < 0 ? INT32_MIN : INT32_MAX;
        bool neg = false;
        uint32_t ua, ub;
        if (a < 0) { ua = (uint32_t)-a; neg = !neg; } else ua = (uint32_t)a;
        if (b < 0) { ub = (uint32_t)-b; neg = !neg; } else ub = (uint32_t)b;
        uint32_t q = ua / ub, r = ua % ub;
        uint32_t frac = 0;
        for (int i = 0; i < 16; i++)
        {
            r <<= 1; /* r < ub < 2^31 so no overflow */
            frac <<= 1;
            if (r >= ub) { r -= ub; frac |= 1; }
        }
        uint32_t res = (q << 16) | frac;
        return neg ? -(int32_t)res : (int32_t)res;
    }

    friend constexpr vfloat operator+(vfloat a, vfloat b) { return raw(a.v + b.v); }
    friend constexpr vfloat operator-(vfloat a, vfloat b) { return raw(a.v - b.v); }
    friend inline vfloat operator*(vfloat a, vfloat b) { return raw(mul(a.v, b.v)); }
    friend inline vfloat operator/(vfloat a, vfloat b) { return raw(div(a.v, b.v)); }
    /* comparisons are tolerant by VF_TOL (see operator int) */
    friend constexpr bool operator<(vfloat a, vfloat b) { return a.v < b.v - VF_TOL; }
    friend constexpr bool operator>(vfloat a, vfloat b) { return a.v > b.v + VF_TOL; }
    friend constexpr bool operator<=(vfloat a, vfloat b) { return a.v <= b.v + VF_TOL; }
    friend constexpr bool operator>=(vfloat a, vfloat b) { return a.v >= b.v - VF_TOL; }
    friend constexpr bool operator==(vfloat a, vfloat b) { return a.v >= b.v - VF_TOL && a.v <= b.v + VF_TOL; }
    friend constexpr bool operator!=(vfloat a, vfloat b) { return !(a == b); }
};


/* Mixed-type overloads. vfloat converts implicitly to int (truncating, like
 * float->int), so every operator needs EXACT overloads for int/float/double
 * operands, otherwise the built-in integer operators become ambiguous. The
 * result type follows C: int op float -> float (here vfloat). */
static inline __attribute__((always_inline)) vfloat operator+(vfloat a, int b) { return a + vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator+(int a, vfloat b) { return vfloat(a) + b; }
static inline __attribute__((always_inline)) vfloat operator+(vfloat a, float b) { return a + vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator+(float a, vfloat b) { return vfloat(a) + b; }
static inline __attribute__((always_inline)) vfloat operator+(vfloat a, double b) { return a + vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator+(double a, vfloat b) { return vfloat(a) + b; }
static inline __attribute__((always_inline)) vfloat operator-(vfloat a, int b) { return a - vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator-(int a, vfloat b) { return vfloat(a) - b; }
static inline __attribute__((always_inline)) vfloat operator-(vfloat a, float b) { return a - vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator-(float a, vfloat b) { return vfloat(a) - b; }
static inline __attribute__((always_inline)) vfloat operator-(vfloat a, double b) { return a - vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator-(double a, vfloat b) { return vfloat(a) - b; }
static inline __attribute__((always_inline)) vfloat operator*(vfloat a, int b) { return a * vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator*(int a, vfloat b) { return vfloat(a) * b; }
static inline __attribute__((always_inline)) vfloat operator*(vfloat a, float b) { return a * vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator*(float a, vfloat b) { return vfloat(a) * b; }
static inline __attribute__((always_inline)) vfloat operator*(vfloat a, double b) { return a * vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator*(double a, vfloat b) { return vfloat(a) * b; }
static inline __attribute__((always_inline)) vfloat operator/(vfloat a, int b) { return a / vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator/(int a, vfloat b) { return vfloat(a) / b; }
static inline __attribute__((always_inline)) vfloat operator/(vfloat a, float b) { return a / vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator/(float a, vfloat b) { return vfloat(a) / b; }
static inline __attribute__((always_inline)) vfloat operator/(vfloat a, double b) { return a / vfloat(b); }
static inline __attribute__((always_inline)) vfloat operator/(double a, vfloat b) { return vfloat(a) / b; }
static inline __attribute__((always_inline)) bool operator<(vfloat a, int b) { return a < vfloat(b); }
static inline __attribute__((always_inline)) bool operator<(int a, vfloat b) { return vfloat(a) < b; }
static inline __attribute__((always_inline)) bool operator<(vfloat a, float b) { return a < vfloat(b); }
static inline __attribute__((always_inline)) bool operator<(float a, vfloat b) { return vfloat(a) < b; }
static inline __attribute__((always_inline)) bool operator<(vfloat a, double b) { return a < vfloat(b); }
static inline __attribute__((always_inline)) bool operator<(double a, vfloat b) { return vfloat(a) < b; }
static inline __attribute__((always_inline)) bool operator>(vfloat a, int b) { return a > vfloat(b); }
static inline __attribute__((always_inline)) bool operator>(int a, vfloat b) { return vfloat(a) > b; }
static inline __attribute__((always_inline)) bool operator>(vfloat a, float b) { return a > vfloat(b); }
static inline __attribute__((always_inline)) bool operator>(float a, vfloat b) { return vfloat(a) > b; }
static inline __attribute__((always_inline)) bool operator>(vfloat a, double b) { return a > vfloat(b); }
static inline __attribute__((always_inline)) bool operator>(double a, vfloat b) { return vfloat(a) > b; }
static inline __attribute__((always_inline)) bool operator<=(vfloat a, int b) { return a <= vfloat(b); }
static inline __attribute__((always_inline)) bool operator<=(int a, vfloat b) { return vfloat(a) <= b; }
static inline __attribute__((always_inline)) bool operator<=(vfloat a, float b) { return a <= vfloat(b); }
static inline __attribute__((always_inline)) bool operator<=(float a, vfloat b) { return vfloat(a) <= b; }
static inline __attribute__((always_inline)) bool operator<=(vfloat a, double b) { return a <= vfloat(b); }
static inline __attribute__((always_inline)) bool operator<=(double a, vfloat b) { return vfloat(a) <= b; }
static inline __attribute__((always_inline)) bool operator>=(vfloat a, int b) { return a >= vfloat(b); }
static inline __attribute__((always_inline)) bool operator>=(int a, vfloat b) { return vfloat(a) >= b; }
static inline __attribute__((always_inline)) bool operator>=(vfloat a, float b) { return a >= vfloat(b); }
static inline __attribute__((always_inline)) bool operator>=(float a, vfloat b) { return vfloat(a) >= b; }
static inline __attribute__((always_inline)) bool operator>=(vfloat a, double b) { return a >= vfloat(b); }
static inline __attribute__((always_inline)) bool operator>=(double a, vfloat b) { return vfloat(a) >= b; }
static inline __attribute__((always_inline)) bool operator==(vfloat a, int b) { return a == vfloat(b); }
static inline __attribute__((always_inline)) bool operator==(int a, vfloat b) { return vfloat(a) == b; }
static inline __attribute__((always_inline)) bool operator==(vfloat a, float b) { return a == vfloat(b); }
static inline __attribute__((always_inline)) bool operator==(float a, vfloat b) { return vfloat(a) == b; }
static inline __attribute__((always_inline)) bool operator==(vfloat a, double b) { return a == vfloat(b); }
static inline __attribute__((always_inline)) bool operator==(double a, vfloat b) { return vfloat(a) == b; }
static inline __attribute__((always_inline)) bool operator!=(vfloat a, int b) { return a != vfloat(b); }
static inline __attribute__((always_inline)) bool operator!=(int a, vfloat b) { return vfloat(a) != b; }
static inline __attribute__((always_inline)) bool operator!=(vfloat a, float b) { return a != vfloat(b); }
static inline __attribute__((always_inline)) bool operator!=(float a, vfloat b) { return vfloat(a) != b; }
static inline __attribute__((always_inline)) bool operator!=(vfloat a, double b) { return a != vfloat(b); }
static inline __attribute__((always_inline)) bool operator!=(double a, vfloat b) { return vfloat(a) != b; }
static inline __attribute__((always_inline)) int& operator+=(int& a, vfloat b) { a = (int)(vfloat(a) + b); return a; }
static inline __attribute__((always_inline)) short& operator+=(short& a, vfloat b) { a = (short)(vfloat(a) + b); return a; }
static inline __attribute__((always_inline)) char& operator+=(char& a, vfloat b) { a = (char)(vfloat(a) + b); return a; }
static inline __attribute__((always_inline)) unsigned char& operator+=(unsigned char& a, vfloat b) { a = (unsigned char)(vfloat(a) + b); return a; }
static inline __attribute__((always_inline)) unsigned short& operator+=(unsigned short& a, vfloat b) { a = (unsigned short)(vfloat(a) + b); return a; }
static inline __attribute__((always_inline)) unsigned int& operator+=(unsigned int& a, vfloat b) { a = (unsigned int)(vfloat(a) + b); return a; }
static inline __attribute__((always_inline)) long& operator+=(long& a, vfloat b) { a = (long)(vfloat(a) + b); return a; }
static inline __attribute__((always_inline)) vfloat& operator+=(vfloat& a, int b) { a = a + vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator+=(vfloat& a, float b) { a = a + vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator+=(vfloat& a, double b) { a = a + vfloat(b); return a; }
static inline __attribute__((always_inline)) int& operator-=(int& a, vfloat b) { a = (int)(vfloat(a) - b); return a; }
static inline __attribute__((always_inline)) short& operator-=(short& a, vfloat b) { a = (short)(vfloat(a) - b); return a; }
static inline __attribute__((always_inline)) char& operator-=(char& a, vfloat b) { a = (char)(vfloat(a) - b); return a; }
static inline __attribute__((always_inline)) unsigned char& operator-=(unsigned char& a, vfloat b) { a = (unsigned char)(vfloat(a) - b); return a; }
static inline __attribute__((always_inline)) unsigned short& operator-=(unsigned short& a, vfloat b) { a = (unsigned short)(vfloat(a) - b); return a; }
static inline __attribute__((always_inline)) unsigned int& operator-=(unsigned int& a, vfloat b) { a = (unsigned int)(vfloat(a) - b); return a; }
static inline __attribute__((always_inline)) long& operator-=(long& a, vfloat b) { a = (long)(vfloat(a) - b); return a; }
static inline __attribute__((always_inline)) vfloat& operator-=(vfloat& a, int b) { a = a - vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator-=(vfloat& a, float b) { a = a - vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator-=(vfloat& a, double b) { a = a - vfloat(b); return a; }
static inline __attribute__((always_inline)) int& operator*=(int& a, vfloat b) { a = (int)(vfloat(a) * b); return a; }
static inline __attribute__((always_inline)) short& operator*=(short& a, vfloat b) { a = (short)(vfloat(a) * b); return a; }
static inline __attribute__((always_inline)) char& operator*=(char& a, vfloat b) { a = (char)(vfloat(a) * b); return a; }
static inline __attribute__((always_inline)) unsigned char& operator*=(unsigned char& a, vfloat b) { a = (unsigned char)(vfloat(a) * b); return a; }
static inline __attribute__((always_inline)) unsigned short& operator*=(unsigned short& a, vfloat b) { a = (unsigned short)(vfloat(a) * b); return a; }
static inline __attribute__((always_inline)) unsigned int& operator*=(unsigned int& a, vfloat b) { a = (unsigned int)(vfloat(a) * b); return a; }
static inline __attribute__((always_inline)) long& operator*=(long& a, vfloat b) { a = (long)(vfloat(a) * b); return a; }
static inline __attribute__((always_inline)) vfloat& operator*=(vfloat& a, int b) { a = a * vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator*=(vfloat& a, float b) { a = a * vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator*=(vfloat& a, double b) { a = a * vfloat(b); return a; }
static inline __attribute__((always_inline)) int& operator/=(int& a, vfloat b) { a = (int)(vfloat(a) / b); return a; }
static inline __attribute__((always_inline)) short& operator/=(short& a, vfloat b) { a = (short)(vfloat(a) / b); return a; }
static inline __attribute__((always_inline)) char& operator/=(char& a, vfloat b) { a = (char)(vfloat(a) / b); return a; }
static inline __attribute__((always_inline)) unsigned char& operator/=(unsigned char& a, vfloat b) { a = (unsigned char)(vfloat(a) / b); return a; }
static inline __attribute__((always_inline)) unsigned short& operator/=(unsigned short& a, vfloat b) { a = (unsigned short)(vfloat(a) / b); return a; }
static inline __attribute__((always_inline)) unsigned int& operator/=(unsigned int& a, vfloat b) { a = (unsigned int)(vfloat(a) / b); return a; }
static inline __attribute__((always_inline)) long& operator/=(long& a, vfloat b) { a = (long)(vfloat(a) / b); return a; }
static inline __attribute__((always_inline)) vfloat& operator/=(vfloat& a, int b) { a = a / vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator/=(vfloat& a, float b) { a = a / vfloat(b); return a; }
static inline __attribute__((always_inline)) vfloat& operator/=(vfloat& a, double b) { a = a / vfloat(b); return a; }

static inline __attribute__((always_inline)) vfloat vf_frac16(unsigned r) { return vfloat::raw((int32_t)(r & 0xFFFF)); }
static inline __attribute__((always_inline)) vfloat vf_abs(vfloat a) { return a.v < 0 ? -a : a; }
static inline __attribute__((always_inline)) vfloat vf_floor(vfloat a) { return vfloat::raw(a.v & ~0xFFFF); }
static inline __attribute__((always_inline)) vfloat vf_ceil(vfloat a) { return vfloat::raw((a.v + 0xFFFF) & ~0xFFFF); }
#endif

#endif
