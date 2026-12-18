//
// Traditional Christmas lights for a real tree indoors: a few strands of seed
// pixels wound on the tree, run by a Pico 2 W, either on the LED budget board
// (three strands of 400) or wired to an output (bank) board (five strands of
// 200).
//
// The show goes round, slowly, through warm white and old-fashioned
// multicolor (red, green, blue, orange, yellow) in the patterns an old light
// controller had: steady, twinkle, slo-glo, waves, a slow chase, plus the
// gold Starlight and some TwinkleFox. Every pattern fades in from the one
// before over a few seconds, so nothing ever cuts. One time round is about
// half an hour, and steady warm white and steady multicolor get the longest
// turns.
//
// On the budget board (PICO_BOARD=led_budget_board, the budget-board preset)
// the strands are on the first outputs of J2, and the star, if there is one,
// on the output after them:
//
//   GP0 -> J2 data 1 -> output 1
//   GP1 -> J2 data 2 -> output 2
//   GP2 -> J2 data 3 -> output 3
//   GP3 -> J2 data 4 -> output 4, the star on top (see IndoorStar.h)
//
// On a bare Pico 2 W the wiring is the same as BankTest (Pico 2 W GPIO ->
// ribbon pin -> output):
//
//   GP2 (pin 4)  -> ribbon 2  -> output 1
//   GP3 (pin 5)  -> ribbon 4  -> output 2
//   GP4 (pin 6)  -> ribbon 6  -> output 3
//   GP5 (pin 7)  -> ribbon 8  -> output 4
//   GP6 (pin 9)  -> ribbon 10 -> output 5
//   GP7 (pin 10) -> ribbon 12 -> output 6, the star on top (see IndoorStar.h)
//
// Ribbon odd pins 1-11 to Pico ground, 13 to 3V3 (pin 36), 15 to VBUS
// (pin 40). Strands that aren't plugged in don't matter, so NUM_STRANDS 5
// works with four strands too.
//
// Progress is printed on USB serial (and UART0), and the Pico's LED blinks
// once a second as a heartbeat. Type ? on the serial port (tio) for the
// controls: + and - for brightness, n and p to skip to the next or previous
// pattern, l to list them.

#include <vector>

#include "Animator.h"
#include "Canvas.h"
#include "ClassicLights.h"
#include "HolidayPalettes.h"
#include "IndoorStar.h"
#include "Starlight.h"
#include "Strip.h"
#include "TwinkleFox.h"
#include "pico/cyw43_arch.h"
#include "pico/printf.h"
#include "pico/stdio.h"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"

//
// Any of these can be overridden from CMake (-DNUM_STRANDS=4 and so on).
#ifdef LED_BUDGET_BOARD
#ifndef NUM_STRANDS
#define NUM_STRANDS 3
#endif
#ifndef START_PIN
#define START_PIN 0
#endif
#ifndef STRAND_LEN
#define STRAND_LEN 400
#endif
#else
#ifndef NUM_STRANDS
#define NUM_STRANDS 5
#endif
#ifndef START_PIN
#define START_PIN 2
#endif
#ifndef STRAND_LEN
#define STRAND_LEN 200
#endif
#endif
//
// The seed pixel star on top of the tree, on its own output after the
// strands. Set STAR_PIN to -1 if there's no star.
#ifndef STAR_PIN
#define STAR_PIN (START_PIN + NUM_STRANDS)
#endif
//
// Out of 255. Seed pixels are bright, and this is a living room: 40 is a
// cozy glow, and keeps five strands to tens of watts even at full white.
// + and - on the serial port change it by BRIGHTNESS_STEP while it runs.
#ifndef BRIGHTNESS
#define BRIGHTNESS 40
#endif
#define BRIGHTNESS_STEP 8
//
// Dithering keeps slow fades smooth at low brightness, but a channel worth
// less than a step or two (the green in a dim red bulb) blinks instead, so
// channels that scale below this many steps aren't dithered. d on the serial
// port cycles through this, dithering everything, and no dithering.
#ifndef DITHER_MIN
#define DITHER_MIN 4
#endif
//
// How long each pattern fades in from the one before.
#define FADE_MS 4000

//
// A minute, in ms. Build the simulator with -DMINUTE_MS=3000 to see the whole
// show go round in a couple of minutes.
#ifndef MINUTE_MS
#define MINUTE_MS 60000
#endif
#define MINUTES(m) ((m) * MINUTE_MS)

class IndoorAnimator : public Animator {
   public:
    IndoorAnimator(Canvas* canvas) : Animator(canvas) {}
    void animationChanged() override {
        printf("Now showing %d: %s\n", pos + 1, animations[pos]->getName());
    }
    //
    // Cuts the current pattern short and starts the one `by` places along
    // (negative goes back), fading in from what's showing now.
    void skip(int by) {
        int n = (int)animations.size();
        if (n == 0) {
            return;
        }
        animations[pos]->finish();
        pos = ((pos + by) % n + n) % n;
        animationChanged();
        uint64_t now = clockUs();
        startAnimation(animations[pos], now - now % usPerFrame + usPerFrame);
    }
    void list() {
        for (int i = 0; i < (int)animations.size(); i++) {
            printf("%c %2d: %s\n", i == pos ? '>' : ' ', i + 1,
                   animations[i]->getName());
        }
    }
};

static IndoorAnimator* show;
static std::vector<Animation*> keep;

//
// Adds an animation to the show, fading in from what came before.
static void add(Animation* a, const char* name, int ms) {
    a->setName(name);
    CrossFade* f = new CrossFade(a, FADE_MS);
    keep.push_back(a);
    keep.push_back(f);
    show->addTimed(f, ms);
}

static void help(Canvas* canvas) {
    printf(
        "IndoorTree controls:\n"
        "  + / -     brightness up / down by %d (now %d, boot %d)\n"
        "  n / space next pattern\n"
        "  p         previous pattern\n"
        "  l         list the patterns\n"
        "  d         dithering: low channels not dithered (boot) / all / off\n"
        "  s         stats\n"
        "  ?         this help\n",
        BRIGHTNESS_STEP, canvas->getBrightness(), BRIGHTNESS);
}

static void printDithering(Renderer* r) {
    if (!r->getDithering()) {
        printf("Dithering off\n");
    } else if (r->getDitherMin() > 0) {
        printf("Dithering on, except channels under %d\n", r->getDitherMin());
    } else {
        printf("Dithering on, every channel\n");
    }
}

//
// Steps through: dithering with the minimum, dithering everything, off.
static void cycleDithering(Renderer* r) {
    if (!r->getDithering()) {
        r->setDithering(true);
        r->setDitherMin(DITHER_MIN);
    } else if (r->getDitherMin() > 0) {
        r->setDitherMin(0);
    } else {
        r->setDithering(false);
    }
    printDithering(r);
}

static void setBrightness(Canvas* canvas, int b) {
    if (b < 1) {
        b = 1;
    }
    if (b > 255) {
        b = 255;
    }
    canvas->setBrightness((uint8_t)b);
    printf("Brightness %d\n", b);
}

//
// Handles whatever's been typed on the serial port, without blocking.
static void pollSerial(Canvas* canvas) {
    int c;
    while ((c = getchar_timeout_us(0)) != PICO_ERROR_TIMEOUT) {
        int b = canvas->getBrightness();
        switch (c) {
            case '+':
            case '=':
                setBrightness(canvas, b < BRIGHTNESS_STEP
                                          ? BRIGHTNESS_STEP
                                          : b + BRIGHTNESS_STEP);
                break;
            case '-':
            case '_':
                setBrightness(canvas, b - BRIGHTNESS_STEP);
                break;
            case 'n':
            case ' ':
                show->skip(1);
                break;
            case 'p':
                show->skip(-1);
                break;
            case 'l':
                show->list();
                break;
            case 'd':
                cycleDithering(canvas->getRenderer());
                break;
            case 's':
                printf("Brightness %d\n", b);
                printDithering(canvas->getRenderer());
                show->printStats();
                break;
            case '?':
            case 'h':
                help(canvas);
                break;
            default:
                break;
        }
    }
}

int main() {
    stdio_init_all();
    //
    // Give the laptop a moment to open the USB serial port so the banner
    // isn't lost, but don't hold the tree dark for long without one.
    for (int i = 0; i < 20 && !stdio_usb_connected(); i++) {
        sleep_ms(100);
    }
    //
    // The cyw43 driver claims its PIO state machine first, so the renderer
    // can't take it.
    bool led = cyw43_arch_init() == 0;
    if (!led) {
        printf("cyw43 init failed, no heartbeat LED\n");
    }

    Canvas canvas(STRAND_LEN);
    for (int i = 0; i < NUM_STRANDS; i++) {
        Strip* s = new Strip(START_PIN + i, STRAND_LEN);
        s->setColorOrder(ColorOrder::ORGB);
        canvas.add(s);
    }
    //
    // The star goes straight to the renderer rather than onto the canvas, so
    // the tree's animations don't draw on it; we draw it ourselves.
    IndoorStar* star = nullptr;
    if (STAR_PIN >= 0) {
        Strip* s = new Strip(STAR_PIN, IndoorStar::length());
        s->setColorOrder(ColorOrder::ORGB);
        canvas.getRenderer()->add(s);
        star = new IndoorStar(s);
    }
    canvas.setBrightness(BRIGHTNESS);
    //
    // Smooth slow fades at low brightness.
    canvas.setDithering(true);
    canvas.getRenderer()->setDitherMin(DITHER_MIN);
    canvas.setup();
    canvas.clear();
    canvas.show();

    IndoorAnimator animator(&canvas);
    show = &animator;

    std::vector<RGB> warm = {ClassicLights::WarmWhite};
    const std::vector<RGB>& multi = ClassicLights::Multicolor;
    std::vector<RGB> redGreen = {RGB(255, 18, 0), RGB(0, 170, 25)};

    add(new ClassicLights(&canvas, warm), "Warm white", MINUTES(5));

    ClassicLights* warmTwinkle =
        new ClassicLights(&canvas, warm, ClassicMode::TWINKLE);
    add(warmTwinkle, "Warm twinkle", MINUTES(3));

    add(new ClassicLights(&canvas, multi), "Multicolor", MINUTES(5));

    add(new ClassicLights(&canvas, multi, ClassicMode::TWINKLE),
        "Multi twinkle", MINUTES(3));

    add(new ClassicLights(&canvas, multi, ClassicMode::SLO_GLO), "Slo-glo",
        MINUTES(2));

    add(new Starlight(&canvas, RGB(213, 150, 20), RGB(255, 240, 200), 15),
        "Starlight", MINUTES(3));

    add(new ClassicLights(&canvas, multi, ClassicMode::IN_WAVES), "In waves",
        MINUTES(2));

    //
    // Old C9s twinkling, slow, with the string resting at a dim warm glow
    // rather than going dark.
    TwinkleFox* c9 = new TwinkleFox(&canvas, 2, 6, 600);
    c9->addPalette(RetroC9Palette);
    c9->setBackground(RGB(12, 5, 1));
    add(c9, "C9 twinkle", MINUTES(3));

    //
    // Quicker and deeper than SLOW_CHASE's default (4 s round, never below
    // 40), which on a tree reads as fading rather than moving: the lit bulbs
    // step one along every half second.
    ClassicLights* chase =
        new ClassicLights(&canvas, redGreen, ClassicMode::SLOW_CHASE);
    chase->setPeriodMs(2000);
    chase->setFloor(8);
    add(chase, "Red-green chase", MINUTES(2));

    TwinkleFox* fairy = new TwinkleFox(&canvas, 2, 7, 600);
    fairy->addPalette(FairyLightPalette);
    add(fairy, "Fairy lights", MINUTES(3));

    printf("IndoorTree: %d strands on GP%d-GP%d, %d pixels each, brightness %d\n",
           NUM_STRANDS, START_PIN, START_PIN + NUM_STRANDS - 1, STRAND_LEN,
           BRIGHTNESS);
    if (star != nullptr) {
        printf("Star on GP%d: %d pixels on the strand, %d showing\n", STAR_PIN,
               IndoorStar::length(), (int)star->getPixels().size());
    }

    help(&canvas);
    animator.init();
    bool ledOn = false;
    uint64_t nextBlink = 0;
    while (true) {
        //
        // Draw the star first, so it goes out with the tree's next frame.
        if (star != nullptr) {
            star->draw(time_us_64());
        }
        animator.step();
        pollSerial(&canvas);
        if (led && time_us_64() >= nextBlink) {
            ledOn = !ledOn;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, ledOn);
            nextBlink = time_us_64() + 500000;
        }
        if (animator.getFrameCount() % 2400 == 0) {
            animator.printStats();
        }
    }
}
