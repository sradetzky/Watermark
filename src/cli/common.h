#pragma once

namespace watermark::cli {
#ifdef _WIN32
using Argument = wchar_t;
#else
using Argument = char;
#endif
int run(int argc, Argument** argv, bool embedding);
}
