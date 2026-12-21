/* P4OS: what PicoTTS needs from its port (components/picotts/P4OS.md).
 *
 * picoos_quick_exp(), as DiUS wrote it for esp-picotts (Apache-2.0): the
 * library's own detects the float layout through a union that does not
 * hold on every target, so picoos.c is compiled with it renamed
 * (CMakeLists.txt) and this one, which builds the double explicitly, takes
 * its place. Not exp(): the signal generator relies on the approximation's
 * error (exp(0) = 1 leaves a DC component that buzzes in the silences). */
#include <stdint.h>
#include <string.h>
#include "picoos.h"

picoos_double picoos_quick_exp(const picoos_double y)
{
    int32_t hi = (int32_t)(1512775.3951951856938297995605697f * y) + 1072632447;
    uint64_t bits = (uint64_t)(uint32_t)hi << 32;
    picoos_double result;
    memcpy(&result, &bits, sizeof(result));
    return result;
}
