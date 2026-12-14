#include "pukevr.cpp"
#include <assert.h>
static int draws;
static float widths[2], heights[2];
static void record(void*, const void*, const void* input, const void*, int, TIntervalI32)
{
    assert(draws < 2);
    const float* matrix = (const float*)((const BYTE*)input + SPI_MATRIX);
    widths[draws] = matrix[0];
    heights[draws++] = matrix[5];
}
static void check(int w, int h, bool same, int load, int expected)
{
    alignas(16) BYTE in[SPI_SIZE] = {};
    *(void**)(in + SPI_ELEMENTS) = in;
    *(void**)(in + SPI_SCENE) = same ? in : nullptr;
    in[SPI_LOADACTION] = (BYTE)load;
    int* rect = (int*)(in + SPI_SCENEVIEWRECT);
    rect[2] = w; rect[3] = h;
    float* matrix = (float*)(in + SPI_MATRIX);
    matrix[0] = 2.f / w; matrix[5] = -2.f / h;
    draws = 0;
    detour_SlatePass(nullptr, nullptr, in, nullptr, 0, {0, 100});
    assert(draws == expected);
    if (expected == 1) assert(widths[0] == 2.f/w && heights[0] == -2.f/h);
    else assert(widths[0] < 2.f/w && widths[1] < 2.f/w);
}
int main()
{
    g_origSlatePass = record; g_hudDup = 1;
    g_fullW = 3840; g_fullH = 2160;
    g_stereoOn = 0;
    check(3840,2160,true,1,1);
    g_stereoOn = 1;
    check(3840,2160,true,1,2);
    check(1024,1024,true,1,1);
    check(3840,2160,false,1,1);
    check(3840,2160,true,2,1);
    g_fullW = 2560; g_fullH = 1440;
    check(2560,1440,true,1,2);
    puts("PASS viewport stereo, native widget size and draw count");
}
