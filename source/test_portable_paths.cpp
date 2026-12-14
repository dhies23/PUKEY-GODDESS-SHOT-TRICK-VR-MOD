#include "pvr_paths.h"
extern "C" __declspec(dllexport) const wchar_t* test_root() { return pvr_root().c_str(); }
extern "C" __declspec(dllexport) int test_files()
{
    PvrCreateDirectory(pvr_path("log"), nullptr);
    FILE* stream = PvrFopen(pvr_path("log/中文路径.txt"), "wb");
    if (!stream) return 1;
    fputs("portable", stream);
    fclose(stream);
    if (PvrGetFileAttributes(pvr_path("log/中文路径.txt")) == INVALID_FILE_ATTRIBUTES) return 2;
    return PvrDeleteFile(pvr_path("log/中文路径.txt")) ? 0 : 3;
}
