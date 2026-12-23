#include "deviceAuth.h"
#include "device_license.h"

/* Both normal inference and model-free ISP tuning use the SDK's device check. */
extern "C" int handpose_license_valid(void)
{
    char path[]=KY50_LICENSE_KEY;
    try { return pvacheckAuth(path); }
    catch(...) { return 0; }
}
