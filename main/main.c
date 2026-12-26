// HOM32, the home hub: figOS (components/figos) with its one app, the devices (components/figos/hub), on the Waveshare
// ESP32-C6-Touch-AMOLED-2.16. It also builds for figOS's two ESP32-S3 boards, which have no radio for the devices.
#include "fig_hub.h"

void app_main(void)
{
    fig_app_register(&HUB_APP);
    fig_run();
}
