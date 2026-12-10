#include <UniversalFhss.h>

void setup()
{
    Serial.begin(115200);
    const SharedFhss::Schedule schedule(0x1234);
    for (uint32_t slot = 0; slot < SharedFhss::kChannels; ++slot)
    {
        Serial.print(slot);
        Serial.print(' ');
        Serial.println(schedule.frequencyHz(slot));
    }
}

void loop() {}
