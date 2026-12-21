#include "Renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "hardware/dma.h"
#include "hardware/irq.h"
#include "ws2811.pio.h"
#include "ws2812.pio.h"

//
// The one and only instance. Namespace-scope, so it's zero-initialized before
// main() runs -- we count on being able to test which DMA channels need
// management.
PIOProgram* pioPrograms[NUM_DMA_CHANNELS] = {nullptr};

/// @brief A comparator that we can use to sort strips by their pin number.
/// @param s1 The first strip
/// @param s2 The second strip
/// @return true if the first strip's pin number is lower than the second's.
bool pinComparator(Strip *s1, Strip *s2) { return s1->getPin() < s2->getPin(); }

/// @brief An alarm function that gets called when the reset delay required at
/// the end of sending data to a strip has elapsed.
/// @param id The alarm that went off
/// @param data A pointer to a StripDelay that we can use to release the
/// semaphore associated with this channel, which will allow us to send data on
/// it again.
/// @return 0, as we do not wish the alarm to repeat.
static int64_t reset_delay_complete(alarm_id_t id, void* data) {
    PIOProgram* pip = (PIOProgram*)data;

    //
    // Reset the alarm, and release the semaphore.
    pip->alarm = 0;
    pip->dma_time += (time_us_64() - pip->dma_start);
    //
    // Release last: once the semaphore is free, the program may be deleted.
    sem_release(&pip->sem);
    return 0;
}

/// @brief An IRQ handler for whatever strips are sending data via DMA. Most
/// examples have a single strip, which is easier. We'll allow for multiple DMA
/// channels in use, which means the handler here will handle any of the defined
/// DMA channels that have completed their transfer and raised an interrupt. The
/// main thing here is to make sure that the delay necessary at the end of
/// sending data has elapsed.
/// @return nothing
static inline void __isr dma_complete_handler() {
    for (unsigned int i = 0; i < NUM_DMA_CHANNELS; i++) {
        // if dma triggered for this channel and it's been used (has a delay
        // associated with it)
        if (pioPrograms[i] && (dma_hw->ints0 & (1 << i))) {
            dma_hw->ints0 = (1 << i);  // clear/ack IRQ
            /* safety check: is there somehow an alarm already running? */
            if (pioPrograms[i]->alarm != 0) {
                cancel_alarm(pioPrograms[i]->alarm); /* cancel it */
            }
            //
            // Set up alarm to wait for the required latch-in time for the LEDs
            // at the end of the transfer, which will release the associated
            // semaphore.
            pioPrograms[i]->alarm = add_alarm_in_us(
                RESET_TIME_US + pioPrograms[i]->drainUs, reset_delay_complete,
                pioPrograms[i], true);
            //
            // Drive the pins for the strips low now that the data has been
            // sent.
            for (int pin = pioPrograms[i]->startPin;
                 pin < pioPrograms[i]->startPin + pioPrograms[i]->size; pin++) {
                gpio_put(pin, 0);
            }
            return;
        }
    }
}

//
// A global letting us know that we've installed the interrupt service routine.
static bool isr_installed = false;

PIOProgram::~PIOProgram() {
    //
    // Wait for the last frame to finish: its DMA, and the reset alarm after
    // it, which releases the semaphore. Otherwise the alarm would go off after
    // we're gone and write to freed memory. A frame takes a few milliseconds
    // at most, so if we've waited this long something else is wrong, and we'll
    // cancel the alarm ourselves.
    if (!sem_acquire_timeout_ms(&sem, 100) && alarm != 0) {
        cancel_alarm(alarm);
        alarm = 0;
    }
    //
    // Stop the channel's interrupt before aborting it, since an abort can
    // raise one (RP2040-E13), and clear anything already pending.
    dma_channel_set_irq0_enabled(dma_channel, false);
    dma_channel_abort(dma_channel);
    dma_channel_acknowledge_irq0(dma_channel);
    dma_channel_unclaim(dma_channel);
    pio_sm_set_enabled(pio, sm, false);
    pio_remove_program_and_unclaim_sm(pio_program, pio, sm, offset);
    if (buffer) {
        free(buffer);
    }
}

Renderer::~Renderer() {
    for (uint8_t* e : ditherError) {
        free(e);
    }
    ditherError.clear();
    for(int i = 0; i < NUM_DMA_CHANNELS; i++) {
        PIOProgram* pip = pioPrograms[i];
        if(pip == nullptr || pip->renderer != this) {
            continue;
        }
        //
        // Take it out of the table first, so the interrupt handler stops
        // looking at it while we take it apart.
        pioPrograms[i] = nullptr;
        delete pip;
    }   
    strips.clear();
    //
    // The interrupt handler is shared by every renderer, so only take it out
    // when the last one with any programs is gone.
    bool anyLeft = false;
    for (int i = 0; i < NUM_DMA_CHANNELS; i++) {
        anyLeft = anyLeft || pioPrograms[i] != nullptr;
    }
    if (isr_installed && !anyLeft) {
        irq_set_enabled(DMA_IRQ_0, false);
        irq_remove_handler(DMA_IRQ_0, dma_complete_handler);
        isr_installed = false;
    }
}

/// @brief Transposes an 8x8 block of bits held in two words, where the rows
/// of the block are the bytes of x then y, most significant byte first, and
/// the columns run from bit 7 to bit 0. From Hacker's Delight, section 7-3.
static inline void transpose8(uint32_t& x, uint32_t& y) {
    uint32_t t;
    t = (x ^ (x >> 7)) & 0x00AA00AA;
    x = x ^ t ^ (t << 7);
    t = (y ^ (y >> 7)) & 0x00AA00AA;
    y = y ^ t ^ (t << 7);
    t = (x ^ (x >> 14)) & 0x0000CCCC;
    x = x ^ t ^ (t << 14);
    t = (y ^ (y >> 14)) & 0x0000CCCC;
    y = y ^ t ^ (t << 14);
    t = (x & 0xF0F0F0F0) | ((y >> 4) & 0x0F0F0F0F);
    y = ((x << 4) & 0xF0F0F0F0) | (y & 0x0F0F0F0F);
    x = t;
}

void Renderer::add(Strip *strip) { strips.push_back(strip); }

void Renderer::setupDithering() {
    if (ditherError.size() == strips.size()) {
        return;
    }
    //
    // We start each remainder at a random value rather than zero. Otherwise
    // every pixel showing the same color would step up and down in lockstep,
    // and a dim fill would visibly pulse as a whole instead of shimmering
    // invisibly.
    for (int i = ditherError.size(); i < strips.size(); i++) {
        int n = strips[i]->getNumPixels() * 3;
        uint8_t* e = (uint8_t*)malloc(n);
        for (int j = 0; j < n; j++) {
            e[j] = random8();
        }
        ditherError.push_back(e);
    }
}

void Renderer::setup() {
    if (setupDone) {
        return;
    }
    if (strips.empty()) {
        //
        // Nothing to render.
        setupDone = true;
        return;
    }

    //
    // We have all our strips, lets break them into contiguous runs of pins
    // so that we can do as much in parallel as possible. We'll start by
    // sorting.
    std::sort(strips.begin(), strips.end(), pinComparator);

    int startIndex = -1;
    int startPin = -1;
    int pinCount = -1;
    for (int i = 0; i < strips.size(); i++) {
        Strip *s = strips[i];
        if (startPin < 0) {
            //
            // Starting a new run.
            startIndex = i;
            startPin = s->getPin();
            pinCount = 1;
        } else if (s->getPin() == startPin + pinCount &&
                   pinCount < NUM_PARALLEL_PINS) {
            //
            // Continuing a run, but no run longer than 8 pins.
            pinCount++;
        } else {
            //
            // End of a run, generate a PIO program for this run of pins.
            addPIOProgram(startIndex, startPin, pinCount);
            startIndex = i;
            startPin = s->getPin();
            pinCount = 1;
        }
    }
    //
    // We have the last one we were counting to add.
    addPIOProgram(startIndex, startPin, pinCount);
    setupDone = true;
}

void Renderer::addPIOProgram(int startIndex, int startPin, int pinCount) {
    PIOProgram* pip = new PIOProgram();
    pip->renderer = this;
    pip->startIndex = startIndex;
    pip->startPin = startPin;
    pip->size = pinCount;
    pip->pio_program = nullptr;
    //
    // Figure out what PIO program we need for this set of pins.
    if (pip->size == 1) {
        switch (strips[startIndex]->getType()) {
            case WS2812:
                pip->pio_program = (pio_program_t*)&ws2812_program;
                break;
            case WS2811:
                pip->pio_program = (pio_program_t*)&ws2811_program;
                break;
        }
    } else {
        switch (strips[startIndex]->getType()) {
            case WS2812:
                pip->pio_program = (pio_program_t*)&ws2812_parallel_program;
                break;
            case WS2811:
                pip->pio_program = (pio_program_t*)&ws2811_parallel_program;
                break;
        }
    }
    // This will find a free pio and state machine for our program (whether
    // serial or parallel) and load it for us.
    //
    // We use
    // pio_claim_free_sm_and_add_program_for_gpio_range (for_gpio_range variant)
    // so we will get a PIO instance suitable for addressing gpios >= 32 if
    // needed and supported by the hardware.
    bool success = pio_claim_free_sm_and_add_program_for_gpio_range(
        pip->pio_program, &pip->pio, &pip->sm, &pip->offset, startPin,
        pip->size, true);
    hard_assert(success);

    if (pip->size == 1) {
        switch (strips[startIndex]->getType()) {
            case WS2812:
                ws2812_program_init(pip->pio, pip->sm, pip->offset,
                                    pip->startPin, 800000);
                break;
            case WS2811:
                ws2811_program_init(pip->pio, pip->sm, pip->offset,
                                    pip->startPin, 800000);
                break;
        }
    } else {
        switch (strips[startIndex]->getType()) {
            case WS2812:
                ws2812_parallel_program_init(pip->pio, pip->sm, pip->offset,
                                             pip->startPin, pip->size, 800000);
                break;
            case WS2811:

                ws2811_parallel_program_init(pip->pio, pip->sm, pip->offset,
                                             pip->startPin, pip->size, 800000);
                break;
        }
    }

    //
    // Claim an unused DMA channel (there's 12 in total,, so this should
    // also usually work out fine)
    pip->dma_channel = dma_claim_unused_channel(false);

    //
    // Flip if there's no DMA channel
    hard_assert(pip->dma_channel != -1);

    //
    // Set up a DMA Channel.
    //
    // Set up the semaphore that we'll use to decide when it's OK to send
    // data the next time. We'll leave it posted for the first time through
    // so that we can send data without delay. Also, we'll put the strip
    // delay into the global array so that the interrupt service routine can
    // find it.
    sem_init(&pip->sem, 1, 1);
    pioPrograms[pip->dma_channel] = pip;

    //
    // Now we'll need a buffer where we can put the pixels while they're
    // being DMA'd. Most examples seem to do this, as I guess we can be
    // modifying the existing pixels while the last bunch are being
    // non-blockingly DMAed to the PIO block.
    //
    // 1.25 us a bit at 800 kHz; 9 words (8 in the joined FIFO and 1 in the
    // OSR) of 24 bits for one strip, or of 4 bit times for a parallel run.
    pip->drainUs = pip->size == 1 ? 9 * 24 * 5 / 4 : 9 * 4 * 5 / 4;
    if (pip->size == 1) {
        pip->buffSize = strips[startIndex]->getNumPixels();
        pip->buffer = calloc(pip->buffSize, sizeof(uint32_t));
        pip->dmaCount = pip->buffSize;
    } else {
        //
        // Each pixel on the strip uses 24 bits of color, this array will
        // have ones where the strips have that bit of color.
        // Size the buffer for the longest strip in the run, so that a
        // longer strip later in the run can't write past the end of it.
        uint maxPixels = 0;
        for (int i = startIndex; i < startIndex + pinCount; i++) {
            maxPixels = MAX(maxPixels, strips[i]->getNumPixels());
        }
        pip->buffSize = maxPixels * 24;
        //
        // 24 bit-planes per pixel always divides by 4, so the bytes pack
        // exactly into words with nothing left over. Allocating as words also
        // guarantees the read address is aligned for a 32-bit DMA.
        pip->dmaCount = pip->buffSize / 4;
        pip->buffer = calloc(pip->dmaCount, sizeof(uint32_t));
    }

    //
    // Either way, we'll be DMAing 32 bits at a time. For a parallel program
    // that's four bit-planes per transfer, each carrying one bit for every
    // strip in the run.
    dma_channel_transfer_size tsize = DMA_SIZE_32;

    //
    // Set up the DMA channel configuration.
    dma_channel_config channel_config =
        dma_channel_get_default_config(pip->dma_channel);
    channel_config_set_transfer_data_size(&channel_config, tsize);
    channel_config_set_dreq(&channel_config,
                            pio_get_dreq(pip->pio, pip->sm, true));
    channel_config_set_read_increment(&channel_config, true);
    channel_config_set_write_increment(&channel_config, false);

    dma_channel_configure(pip->dma_channel, &channel_config,
                          &pip->pio->txf[pip->sm], NULL, 1, false);

    if (!isr_installed) {
        //
        // We only want to install the handler once, which we'll do the
        // first time that we configure a DMA channel.
        irq_set_exclusive_handler(DMA_IRQ_0, dma_complete_handler);
        irq_set_enabled(DMA_IRQ_0, true);
        isr_installed = true;
    }
    dma_channel_set_irq0_enabled(pip->dma_channel, true);

    //
    // Set the drive strength on the pins.
    for (int i = 0; i < pinCount; i++) {
        pio_gpio_init(pip->pio, startPin + i);
        gpio_set_drive_strength(startPin + i, GPIO_DRIVE_STRENGTH_4MA);
    }

}

void Renderer::render() {
    if (!setupDone) {
        setup();
    }
    if (dithering) {
        setupDithering();
    }
    for(int i = 0; i < NUM_DMA_CHANNELS; i++) {
        PIOProgram* pip = pioPrograms[i];
        if(pip == nullptr || pip->renderer != this) {
            continue;
        }
        pip->stats.start();
        if (sem_available(&pip->sem) == 0) {
            pip->nblocked++;
        }
        sem_acquire_blocking(&pip->sem);
        //
        // We need to fill the buffer that we'll DMA to the PIO program. How
        // we fill it depends on how many strips we're sending.
        //
        // We want to track how long it takes to set up the data for the
        // DMA.
        dw.start();

        //
        // Let's start by zeroing the buffer.
        if (pip->size == 1) {
            memset(pip->buffer, 0, pip->buffSize * sizeof(uint32_t));
            //
            // One strip, just put the data in the buffer according to the
            // color order after scaling by the strip's brightness.
            Strip *s = strips[pip->startIndex];
            RGB* data = s->getData();
            uint32_t* pb = (uint32_t*)pip->buffer;
            uint8_t* err = dithering ? ditherError[pip->startIndex] : nullptr;
            for (int i = 0; i < s->getNumPixels(); i++, pb++, data++) {
                //
                // Note that we're shifting by 8 here because the PIO
                // program will be pulling 24 bits and it wants those 24
                // bits in the most significant place.
                if (err != nullptr) {
                    *pb = processPixel(*data, s, err) << 8u;
                    err += 3;
                } else {
                    *pb = processPixel(*data, s) << 8u;
                }
            }
        } else {
            //
            // We'll need to turn the data for multiple strips into bit
            // planes: byte k of a pixel's 24 has bit n set when bit 23-k of
            // strip n's color is set. Rather than test and set those bits one
            // at a time, we gather one color byte from each of the (up to) 8
            // strips into an 8x8 block of bits and transpose the block, which
            // gives us 8 output bytes in about a dozen operations. Strips
            // we don't have, or that are shorter than the others, contribute
            // zeros.
            int np = pip->buffSize / 24;
            int size = pip->size;
            Strip* ss[NUM_PARALLEL_PINS];
            RGB* data[NUM_PARALLEL_PINS];
            int len[NUM_PARALLEL_PINS];
            uint8_t* err[NUM_PARALLEL_PINS];
            for (int sn = 0; sn < size; sn++) {
                ss[sn] = strips[pip->startIndex + sn];
                data[sn] = ss[sn]->getData();
                len[sn] = ss[sn]->getNumPixels();
                err[sn] = dithering ? ditherError[pip->startIndex + sn] : nullptr;
            }
            uint8_t* pb = (uint8_t*)pip->buffer;
            for (int j = 0; j < np; j++, pb += 24) {
                //
                // For each of the three color bytes, lo holds the byte from
                // strips 0-3 and hi holds the byte from strips 4-7, with
                // strip n's byte in bits 8n..8n+7 of its word.
                uint32_t hi[3] = {0, 0, 0};
                uint32_t lo[3] = {0, 0, 0};
                for (int sn = 0; sn < size; sn++) {
                    if (j >= len[sn]) {
                        continue;
                    }
                    uint32_t val;
                    if (err[sn] != nullptr) {
                        val = processPixel(data[sn][j], ss[sn], err[sn] + 3 * j);
                    } else {
                        val = processPixel(data[sn][j], ss[sn]);
                    }
                    uint32_t* w = sn < 4 ? lo : hi;
                    int shift = 8 * (sn & 3);
                    w[0] |= ((val >> 16) & 0xFF) << shift;
                    w[1] |= ((val >> 8) & 0xFF) << shift;
                    w[2] |= (val & 0xFF) << shift;
                }
                for (int c = 0; c < 3; c++) {
                    transpose8(hi[c], lo[c]);
                    //
                    // The transpose leaves the bytes most significant first,
                    // so swap them into memory order.
                    uint32_t a = __builtin_bswap32(hi[c]);
                    uint32_t b = __builtin_bswap32(lo[c]);
                    memcpy(pb + 8 * c, &a, 4);
                    memcpy(pb + 8 * c + 4, &b, 4);
                }
            }
        }
        dw.finish();

        //
        // We'll keep track of the time for the DMA ops.
        pip->dma_start = time_us_64();

        dma_channel_set_read_addr(pip->dma_channel, pip->buffer, false);
        dma_channel_set_trans_count(pip->dma_channel, pip->dmaCount, true);

        pip->stats.finish();
    }
    renderCount++;
}

uint32_t Renderer::getBlockedCount() {
    uint32_t nb = 0;
    for(int i = 0; i < NUM_DMA_CHANNELS; i++) {
        PIOProgram* pip = pioPrograms[i];
        if(pip == nullptr || pip->renderer != this) {
            continue;
        }
        nb += pip->nblocked;
    }   
    return nb;
}

uint64_t Renderer::getDMATime() {
    uint64_t dt = 0;
    for(int i = 0; i < NUM_DMA_CHANNELS; i++) {
        PIOProgram* pip = pioPrograms[i];
        if(pip == nullptr || pip->renderer != this) {
            continue;
        }
        dt += pip->dma_time;
    }
    return dt;
}
