// YM2610 through ymfm (BSD-3-Clause, Aaron Giles). Two copies of the chip:
//  "ctl" runs with the Z80 (main core): register writes, timers, status and the IRQ line. It never makes samples.
//  "mix" replays the same writes, frame by frame, and makes the samples (core 2 on the 3DS).
#include "ymfm_opn.h"
#include <cstdint>
#include <cstring>
extern "C" {
#include "tz.h"
}

namespace {
struct iface : public ymfm::ymfm_interface {
    int32_t timer[2] = { -1, -1 };
    bool irq = false;
    const uint8_t *rom[2] = { nullptr, nullptr };
    uint32_t romsize[2] = { 0, 0 };
    void ymfm_set_timer(uint32_t t, int32_t clocks) override { timer[t] = clocks; }
    void ymfm_update_irq(bool a) override { irq = a; }
    uint8_t ymfm_external_read(ymfm::access_class type, uint32_t address) override
    {
        int k = type == ymfm::ACCESS_ADPCM_A ? 0 : type == ymfm::ACCESS_ADPCM_B ? 1 : -1;
        if (k < 0 || !rom[k] || !romsize[k]) return 0;
        return rom[k][address % romsize[k]];
    }
    void advance(int32_t clocks)
    {
        for (int t = 0; t < 2; t++)
            if (timer[t] >= 0) {
                timer[t] -= clocks;
                if (timer[t] < 0) {
                    int32_t over = -timer[t];
                    timer[t] = -1;
                    m_engine->engine_timer_expired(t);       // may set the timer again
                    if (timer[t] > over) timer[t] -= over;
                }
            }
    }
};
iface ctl_if, mix_if;
ymfm::ym2610 *ctl, *mix;
}

extern "C" {

void tz_ym_init(const uint8_t *a, uint32_t an, const uint8_t *b, uint32_t bn)
{
    for (iface *i : { &ctl_if, &mix_if }) { i->rom[0] = a; i->romsize[0] = an; i->rom[1] = b; i->romsize[1] = bn; }
    if (!ctl) { ctl = new ymfm::ym2610(ctl_if); ctl->set_fidelity(ymfm::OPN_FIDELITY_MIN); }
    if (!mix) { mix = new ymfm::ym2610(mix_if); mix->set_fidelity(ymfm::OPN_FIDELITY_MIN); }
    ctl->reset(); mix->reset();
    ctl_if.timer[0] = ctl_if.timer[1] = mix_if.timer[0] = mix_if.timer[1] = -1;
}
void tz_ym_ctl_reset(void) { ctl->reset(); ctl_if.timer[0] = ctl_if.timer[1] = -1; }
void tz_ym_mix_reset(void) { mix->reset(); mix_if.timer[0] = mix_if.timer[1] = -1; }
void tz_ym_ctl_write(int port, uint8_t d) { ctl->write(port & 3, d); }
uint8_t tz_ym_ctl_read(int port) { return ctl->read(port & 3); }
int tz_ym_ctl_irq(void) { return ctl_if.irq; }
void tz_ym_ctl_advance(int32_t clocks) { ctl_if.advance(clocks); }
int tz_ym_ctl_will_fire(int32_t clocks) { for (int t = 0; t < 2; t++) if (ctl_if.timer[t] >= 0 && ctl_if.timer[t] - clocks < 0) return 1; return 0; }
void tz_ym_mix_write(int port, uint8_t d) { mix->write(port & 3, d); }
/* one sample at clock / 144: fm/adpcm left and right, ssg */
void tz_ym_mix_generate(int32_t *l, int32_t *r, int32_t *ssg)
{
    ymfm::ym2610::output_data o;
    mix->generate(&o, 1);
    *l = o.data[0]; *r = o.data[1]; *ssg = o.data[2];
    mix_if.advance(144);
}

}
