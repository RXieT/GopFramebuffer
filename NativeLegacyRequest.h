// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Original SwapSetLayer sets the update bit and clears the disable bit for
// a nonnull surface; a null surface sets both. SwapSetBackgroundColor sets
// bit 31 in both masks and writes opaque RGB. These are masks, not counts.
// This backend only copies one complete premultiplied BGRA layer over black.
// Other layers, unknown bits and nonblack backgrounds require composition.
static inline int native_legacy_single_layer_state(uint32_t updated,
    uint32_t disabled, uint32_t background) {
    const uint32_t known = 0x8000000fU;
    if (((updated | disabled) & ~known) || (disabled & ~updated) ||
        (updated & ~disabled) != 1U) return 0;
    if (updated & 0x80000000U)
        return (disabled & 0x80000000U) && background == 0xff000000U;
    return background == 0;
}

// A swap that disables every updated layer over the black background asks the
// display to show nothing. It carries no surface; presenting it is a solid fill,
// not composition. Bit 31 is the background pseudo-layer, as above.
static inline int native_legacy_blank_state(uint32_t updated,
    uint32_t disabled, uint32_t background) {
    const uint32_t known = 0x8000000fU;
    if (((updated | disabled) & ~known) || !updated || updated != disabled) return 0;
    if (updated & 0x80000000U) return background == 0xff000000U;
    return background == 0;
}

// IOSurface rows and allocation have independent alignment. Copy visible
// pixels only, after bounding every row in the real memory descriptor.
static inline int native_legacy_surface_bounds(uint32_t width,uint32_t height,
    uint64_t stride,uint64_t allocation,uint64_t descriptorBytes) {
    if (!width || !height || width>16384 || height>16384 ||
        stride<(uint64_t)width*4 || stride>UINT64_MAX/height) return 0;
    return allocation>=stride*height && descriptorBytes>=allocation;
}

// The GOP destination is device memory: use aligned scalar pixel stores,
// never a general memcpy that may issue unaligned or wider device accesses.
// The source is normal mapped IOSurface memory and may have padded rows.
static inline int native_legacy_copy_layout(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride, const void *source,
    uint64_t sourceBytes, uint64_t sourceStride, uint32_t width, uint32_t height) {
    uintptr_t dst=(uintptr_t)destination, src=(uintptr_t)source;
    if (!dst || !src || (dst&3) || (destinationStride&3) ||
        !native_legacy_surface_bounds(width,height,destinationStride,destinationBytes,destinationBytes) ||
        !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) ||
        destinationBytes>UINTPTR_MAX || sourceBytes>UINTPTR_MAX ||
        dst>UINTPTR_MAX-destinationBytes || src>UINTPTR_MAX-sourceBytes) return 0;
    return 1;
}
static inline int native_legacy_fill_pixels(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride,
    uint32_t width, uint32_t height, uint32_t value) {
    uintptr_t dst=(uintptr_t)destination;
    if (!dst || (dst&3) || (destinationStride&3) ||
        !native_legacy_surface_bounds(width,height,destinationStride,destinationBytes,destinationBytes) ||
        destinationBytes>UINTPTR_MAX || dst>UINTPTR_MAX-destinationBytes) return 0;
    for (uint32_t row=0;row<height;++row) {
        volatile uint32_t *out=(volatile uint32_t *)(dst+row*destinationStride);
        for (uint32_t column=0;column<width;++column)out[column]=value;
    }
    return 1;
}
// Observation only: count pixels whose color channels are not all zero and their bounding box, so
// hardware photographs can tell an empty compositor frame from a display-path loss. out = count, minx,
// miny, maxx, maxy (min fields are UINT64_MAX and max fields 0 when every pixel is black).
static inline int native_legacy_frame_scan(const void *source, uint64_t sourceBytes,
    uint64_t sourceStride, uint32_t width, uint32_t height, uint64_t out[5]) {
    out[0]=0;out[1]=UINT64_MAX;out[2]=UINT64_MAX;out[3]=0;out[4]=0;
    uintptr_t src=(uintptr_t)source;
    if (!src || !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) ||
        sourceBytes>UINTPTR_MAX || src>UINTPTR_MAX-sourceBytes) return 0;
    for (uint32_t row=0;row<height;++row) {
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        for (uint32_t column=0;column<width;++column) {
            const unsigned char *pixel=in+(uint64_t)column*4;
            if (pixel[0]|pixel[1]|pixel[2]) {
                ++out[0];
                if (column<out[1]) out[1]=column;
                if (row<out[2]) out[2]=row;
                if (column>out[3]) out[3]=column;
                if (row>out[4]) out[4]=row;
            }
        }
    }
    return 1;
}
// Observation only: first-fit table of the first four distinct pixel values (with alpha) and their
// counts; every further distinct value is counted in *other.
static inline int native_legacy_frame_colors(const void *source, uint64_t sourceBytes,
    uint64_t sourceStride, uint32_t width, uint32_t height,
    uint32_t colors[4], uint64_t counts[4], uint64_t *other) {
    for (unsigned i=0;i<4;++i){colors[i]=0;counts[i]=0;}
    *other=0;
    uintptr_t src=(uintptr_t)source;
    if (!src || !native_legacy_surface_bounds(width,height,sourceStride,sourceBytes,sourceBytes) ||
        sourceBytes>UINTPTR_MAX || src>UINTPTR_MAX-sourceBytes) return 0;
    unsigned used=0;
    for (uint32_t row=0;row<height;++row) {
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        for (uint32_t column=0;column<width;++column) {
            const unsigned char *pixel=in+(uint64_t)column*4;
            uint32_t value=(uint32_t)pixel[0] | ((uint32_t)pixel[1]<<8) | ((uint32_t)pixel[2]<<16) | ((uint32_t)pixel[3]<<24);
            unsigned i=0;
            while (i<used && colors[i]!=value) ++i;
            if (i<used) ++counts[i];
            else if (used<4) {colors[used]=value;counts[used]=1;++used;}
            else ++*other;
        }
    }
    return 1;
}
static inline int native_legacy_copy_pixels(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride, const void *source,
    uint64_t sourceBytes, uint64_t sourceStride, uint32_t width, uint32_t height) {
    if (!native_legacy_copy_layout(destination,destinationBytes,destinationStride,
        source,sourceBytes,sourceStride,width,height)) return 0;
    uintptr_t dst=(uintptr_t)destination, src=(uintptr_t)source;
    // Source and destination are both BGRA8888 little-endian words, so the pixels move unchanged. Use aligned 64-bit
    // device stores (four per iteration) instead of byte-wise pixel assembly: the stores into device memory dominate.
    // The destination base and stride are 8-byte aligned in practice (checked here); otherwise 32-bit stores remain.
    int wide=!(dst&7) && !(destinationStride&7);
    for (uint32_t row=0;row<height;++row) {
        volatile uint32_t *out=(volatile uint32_t *)(dst+row*destinationStride);
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        uint32_t column=0;
        if (wide) {
            volatile uint64_t *out64=(volatile uint64_t *)out;
            for (;column+8<=width;column+=8) {
                uint64_t a,b,c,d;
                __builtin_memcpy(&a,in+(uint64_t)column*4,8);__builtin_memcpy(&b,in+(uint64_t)column*4+8,8);
                __builtin_memcpy(&c,in+(uint64_t)column*4+16,8);__builtin_memcpy(&d,in+(uint64_t)column*4+24,8);
                out64[column/2]=a;out64[column/2+1]=b;out64[column/2+2]=c;out64[column/2+3]=d;
            }
        }
        for (;column<width;++column) {
            uint32_t value;
            __builtin_memcpy(&value,in+(uint64_t)column*4,4);
            out[column]=value;
        }
    }
    return 1;
}

// Differential copy for the slow scanout memory: only 64-byte blocks that differ from the previous frame (kept in an ordinary
// cached shadow buffer, rows packed at width*4) are stored to the device mapping. The shadow must start from a full copy
// (valid=0 copies everything). Returns the number of bytes stored, or UINT64_MAX when the geometry needs the plain copy.
static inline uint64_t native_legacy_copy_diff(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride, const void *source,
    uint64_t sourceBytes, uint64_t sourceStride, uint32_t width, uint32_t height,
    void *shadow, int valid) {
    if (!native_legacy_copy_layout(destination,destinationBytes,destinationStride,
        source,sourceBytes,sourceStride,width,height)) return UINT64_MAX;
    uintptr_t dst=(uintptr_t)destination, src=(uintptr_t)source;
    if (!shadow || ((uintptr_t)shadow&7) || (dst&7) || (destinationStride&7) || (width&1)) return UINT64_MAX;
    uint64_t stored=0;
    const uint32_t words=width/2;
    for (uint32_t row=0;row<height;++row) {
        volatile uint64_t *out=(volatile uint64_t *)(dst+row*destinationStride);
        const unsigned char *in=(const unsigned char *)(src+row*sourceStride);
        uint64_t *old=(uint64_t *)((unsigned char *)shadow+(uint64_t)row*width*4);
        uint32_t w=0;
        for (;w+8<=words;w+=8) {
            uint64_t v[8];
            __builtin_memcpy(v,in+(uint64_t)w*8,64);
            if (valid && !((v[0]^old[w])|(v[1]^old[w+1])|(v[2]^old[w+2])|(v[3]^old[w+3])|
                           (v[4]^old[w+4])|(v[5]^old[w+5])|(v[6]^old[w+6])|(v[7]^old[w+7]))) continue;
            for (unsigned i=0;i<8;++i){out[w+i]=v[i];old[w+i]=v[i];}
            stored+=64;
        }
        for (;w<words;++w) {
            uint64_t v;
            __builtin_memcpy(&v,in+(uint64_t)w*8,8);
            if (valid && v==old[w]) continue;
            out[w]=v;old[w]=v;stored+=8;
        }
    }
    return stored;
}

static inline uint32_t native_legacy_lerp_bgra(uint32_t a, uint32_t b, uint32_t w) {
    const uint32_t iw = 256u - w;
    const uint32_t rb = ((((a & 0x00ff00ffu) * iw + (b & 0x00ff00ffu) * w + 0x00800080u) >> 8) & 0x00ff00ffu);
    const uint32_t gg = ((((a & 0x0000ff00u) * iw + (b & 0x0000ff00u) * w + 0x00008000u) >> 8) & 0x0000ff00u);
    return 0xff000000u | rb | gg;
}

// Bilinearly scale a BGRA8888 source sub-rectangle into a panel destination rectangle (filling any letterbox border
// over opaque black), writing each completed row to device memory with aligned 64-bit stores.
// Caller supplies scratch row buffers: rowBuf (>= dstWidth u32), xLo (>= dstRectW u32), xHi (>= dstRectW u32), xW (>= dstRectW u16).
static inline int native_legacy_scale_copy_bgra(volatile void *destination,
    uint64_t destinationBytes, uint64_t destinationStride, uint32_t dstWidth, uint32_t dstHeight,
    uint32_t dx, uint32_t dy, uint32_t dw, uint32_t dh,
    const void *source, uint64_t sourceBytes, uint64_t sourceStride,
    uint32_t sx, uint32_t sy, uint32_t sw, uint32_t sh,
    uint32_t *rowBuf, uint32_t *xLo, uint32_t *xHi, uint16_t *xW) {
    uintptr_t dst=(uintptr_t)destination, src=(uintptr_t)source;
    if (!dst || !src || !rowBuf || !xLo || !xHi || !xW || (dst&3) || (destinationStride&3) ||
        !dw || !dh || !sw || !sh || dx>dstWidth || dy>dstHeight || dw>dstWidth-dx || dh>dstHeight-dy ||
        sx>16384u || sy>16384u || sw>16384u || sh>16384u ||
        !native_legacy_surface_bounds(dstWidth,dstHeight,destinationStride,destinationBytes,destinationBytes) ||
        !native_legacy_surface_bounds(sx+sw,sy+sh,sourceStride,sourceBytes,sourceBytes) ||
        destinationBytes>UINTPTR_MAX || sourceBytes>UINTPTR_MAX ||
        dst>UINTPTR_MAX-destinationBytes || src>UINTPTR_MAX-sourceBytes) return 0;
    for (uint32_t x=0;x<dw;++x) {
        int64_t p=((int64_t)x*2+1)*(int64_t)sw*256/((int64_t)dw*2)-128;
        if (p<=0) { xLo[x]=sx; xHi[x]=sx; xW[x]=0; }
        else if (p>=(int64_t)(sw-1)*256) { xLo[x]=sx+sw-1; xHi[x]=sx+sw-1; xW[x]=0; }
        else { uint32_t lo=sx+(uint32_t)(p>>8); xLo[x]=lo; xHi[x]=lo+1; xW[x]=(uint16_t)(p&255); }
    }
    const int wide=!(dst&7) && !(destinationStride&7);
    const uint32_t right=dx+dw, bottom=dy+dh;
    for (uint32_t y=0;y<dstHeight;++y) {
        if (y<dy || y>=bottom) {
            for (uint32_t x=0;x<dstWidth;++x) rowBuf[x]=0xff000000u;
        } else {
            for (uint32_t x=0;x<dx;++x) rowBuf[x]=0xff000000u;
            int64_t py=((int64_t)(y-dy)*2+1)*(int64_t)sh*256/((int64_t)dh*2)-128;
            uint32_t yLo,yHi,yW;
            if (py<=0) { yLo=sy; yHi=sy; yW=0; }
            else if (py>=(int64_t)(sh-1)*256) { yLo=sy+sh-1; yHi=sy+sh-1; yW=0; }
            else { yLo=sy+(uint32_t)(py>>8); yHi=yLo+1; yW=(uint32_t)(py&255); }
            const uint32_t *in0=(const uint32_t *)(src+(uint64_t)yLo*sourceStride);
            const uint32_t *in1=(const uint32_t *)(src+(uint64_t)yHi*sourceStride);
            if (!yW) {
                for (uint32_t x=0;x<dw;++x) {
                    const uint32_t w=xW[x];
                    const uint32_t c0=in0[xLo[x]];
                    rowBuf[dx+x]=w?native_legacy_lerp_bgra(c0,in0[xHi[x]],w):(0xff000000u|c0);
                }
            } else {
                for (uint32_t x=0;x<dw;++x) {
                    const uint32_t w=xW[x], l=xLo[x], h=xHi[x];
                    const uint32_t top=w?native_legacy_lerp_bgra(in0[l],in0[h],w):in0[l];
                    const uint32_t bot=w?native_legacy_lerp_bgra(in1[l],in1[h],w):in1[l];
                    rowBuf[dx+x]=native_legacy_lerp_bgra(top,bot,yW);
                }
            }
            for (uint32_t x=right;x<dstWidth;++x) rowBuf[x]=0xff000000u;
        }
        volatile uint32_t *out=(volatile uint32_t *)(dst+(uint64_t)y*destinationStride);
        uint32_t col=0;
        if (wide) {
            volatile uint64_t *out64=(volatile uint64_t *)out;
            const uint64_t *in64=(const uint64_t *)rowBuf;
            for (;col+8<=dstWidth;col+=8) {
                out64[col/2]=in64[col/2]; out64[col/2+1]=in64[col/2+1];
                out64[col/2+2]=in64[col/2+2]; out64[col/2+3]=in64[col/2+3];
            }
        }
        for (;col<dstWidth;++col) out[col]=rowBuf[col];
    }
    return 1;
}
