/**
 * @file headless_runner.cpp
 * @brief Платформа без окна: для CI и автоматических прогонов.
 */
#include "headless_runner.h"
#include "../../core/job_system.h"

namespace platform {

u32 runHeadless(HeadlessPlatform& /*platform*/, App& a, u32 maxFrames) {
    const bool ownJobs = !jobs::gJobs.running();
    if (ownJobs) jobs::gJobs.start();

    u32 frames = 0;
    while (frames < maxFrames && !a.wantsQuit() && a.wantsFrames()) {
        a.frame();
        ++frames;
    }
    a.shutdown();

    if (ownJobs) jobs::gJobs.stop();
    return frames;
}

} // namespace platform
