#include "Icicles.h"

Drip::Drip(Canvas* canvas, ColorMap* colorMap, uint pos, uint length,
           uint tailLen, Direction direction)
    : Animation(canvas, colorMap),
      dp(pos),
      length(length),
      tailLen(tailLen),
      direction(direction) {}

void Drip::init() {
    switch (direction) {
        case LEFT:
            dp = canvas->getWidth() - 1;
            break;
        case RIGHT:
            dp = 0;
            break;
        case UP:
            dp = 0;
            break;
        case DOWN:
            dp = canvas->getHeight() - 1;
            break;
    }
    state = DRIPPING;
    speed = 0.01;
    landed = false;
    justLanded = false;
}

void Drip::setPos(uint pos) { this->pos = pos; }

bool Drip::step() {
    justLanded = false;
    switch (state) {
        case DRIPPING:

            //
            // 40% chance of moving down a notch.
            if (random16(100) < 20) {
                switch (direction) {
                    case LEFT:
                        dp--;
                        if (dp < canvas->getWidth() - length) {
                            state = FALLING;
                        }
                        break;
                    case DOWN:
                        dp--;
                        if (dp < canvas->getHeight() - length) {
                            state = FALLING;
                        }
                        break;
                    case RIGHT:
                    case UP:
                        dp++;
                        if (dp > length) {
                            state = FALLING;
                        }
                        break;
                }
            }

            //
            // Draw the drip with the brightest color.
            switch (direction) {
                case LEFT:
                    canvas->set(dp, pos, colorMap->getColor(0));
                    break;
                case RIGHT:
                    canvas->set(dp, pos, colorMap->getColor(0));
                    break;
                case UP:
                    canvas->set(pos, dp, colorMap->getColor(0));
                    break;
                case DOWN:
                    canvas->set(pos, dp, colorMap->getColor(0));
                    break;
            }
            break;
        case FALLING:

            //
            // Move the drip down faster.
            dp += speed;
            switch (direction) {
                case LEFT:
                    //
                    // The drip falls until its tail has gone into the
                    // bottom, and splashes when its head gets there.
                    if (dp < bottom - tailLen) {
                        state = DRIPPING;
                        init();
                        return true;
                    }
                    if (!landed && dp <= bottom) {
                        landed = true;
                        justLanded = true;
                    }
                    if (dp >= bottom) {
                        canvas->set(dp, pos, colorMap->getColor(0));
                    }
                    for (int i = 0; i < tailLen; i++) {
                        if (dp + i + 1 >= bottom) {
                            canvas->set(dp + i + 1, pos,
                                        colorMap->getColor(i + 1));
                        }
                    }
                    break;
                case RIGHT:
                    if (dp >= canvas->getWidth()) {
                        state = DRIPPING;
                        init();
                        return true;
                    }
                    canvas->set(dp, pos, colorMap->getColor(0));
                    for (int i = 0; i < tailLen; i++) {
                        canvas->set(dp - i + 1, pos, colorMap->getColor(i + 1));
                    }
                    break;
                case UP:
                    if (dp >= canvas->getHeight()) {
                        state = DRIPPING;
                        init();
                        return true;
                    }
                    canvas->set(pos, dp, colorMap->getColor(0));
                    for (int i = 0; i < tailLen; i++) {
                        canvas->set(pos, dp - i + 1, colorMap->getColor(i + 1));
                    }
                    break;
                case DOWN:
                    if (dp < bottom) {
                        state = DRIPPING;
                        init();
                        justLanded = true;
                        return true;
                    }
                    canvas->set(pos, dp, colorMap->getColor(0));
                    for (int i = 0; i < tailLen; i++) {
                        canvas->set(pos, dp + i + 1, colorMap->getColor(i + 1)) ;
                    }
                    break;
            }

            switch (direction) {
                case LEFT:
                case DOWN:
                    if (speed > -MAX_SPEED) {
                        speed -= 0.1;
                    } else {
                        speed = -MAX_SPEED;
                    }
                    break;
                case UP:
                case RIGHT:
                    if (speed < MAX_SPEED) {
                        speed += 0.1;
                    } else {
                        speed = MAX_SPEED;
                    }
                    break;
            }
            break;
    }
    return true;
}

Icicle::Icicle(Canvas* canvas, ColorMap* colorMap, uint pos, uint length,
               Direction direction, RGB color)
    : Animation(canvas, colorMap),
      pos(pos),
      length(length),
      direction(direction) {
    drip = new Drip(canvas, colorMap, pos, length, 5, direction);
}

Icicle::~Icicle() { delete drip; }

void Icicle::setPos(uint pos) {
    this->pos = pos;
    drip->setPos(pos);
}

void Icicle::init() {
    drip->init();
    splashing = false;
}

bool Icicle::step() {
    //
    // Draw the icicle
    for (uint i = 0; i < length; i++) {
        switch (direction) {
            case LEFT:
                canvas->set(canvas->getWidth() - i, pos, colorMap->getColor(2));
                break;
            case RIGHT:
                canvas->set(0 + i, pos, colorMap->getColor(2));
                break;
            case UP:
                canvas->set(pos + i, 0, colorMap->getColor(2));
                break;
            case DOWN:
                canvas->set(pos, canvas->getHeight() - i, colorMap->getColor(2));
                break;
        }
    }

    //
    // Step the drip after the icicle, so the bright drip is drawn on top of
    // the icicle body instead of being overwritten by it.
    drip->step();
    return true;
}

Icicles::Icicles(Canvas* canvas, ColorMap* colorMap, uint numIcicles,
                 uint length, RGB color)
    : Animation(canvas, colorMap), numIcicles(numIcicles) {
    icicles = new Icicle*[numIcicles];

    //
    // Create a color map that goes from the brightest color to the dimmest.
    this->colorMap->addColor(color);

    //
    // Ripping off fadeToBlack from FastLED, but for colors.
    for (int i = 0; i < this->colorMap->getSize(); i++) {
        this->colorMap->addColor(color.nscale8(128));
    }

    for (uint i = 0; i < numIcicles; i++) {
        icicles[i] = new Icicle(canvas, this->colorMap, 0, length + random16(0, 6),
                                LEFT, color);
    }
}

void Icicles::init() {
    //
    // We're going to handle the brightness around here.
    for (int i = 0; i < numIcicles; i++) {
        icicles[i]->setPos(canvas->getHeight() + 1);
    }
    for (int i = 0; i < numIcicles; i++) {
        bool made = false;
        uint pos = 0;
        while (!made) {
            pos = random16(0, canvas->getHeight());
            if (i == 0) {
                icicles[i]->setPos(pos);
                made = true;
            } else {
                for (int j = 0; j < i; j++) {
                    if (icicles[j]->pos == pos) {
                        break;
                    } else {
                        made = true;
                    }
                }
            }
        }
        icicles[i]->setPos(pos);
        icicles[i]->drip->setBottom(bottomFor(pos));
        icicles[i]->init();
    }
    clockUs = 0;
}

Icicles::~Icicles() {
    for (uint i = 0; i < numIcicles; i++) {
        delete icicles[i];
    }
    delete[] icicles;
}

//
// The splash: when a drop lands, a little glow runs out sideways along the
// bottom to the rows on either side, a row every SPLASH_SPREAD_US, each a bit
// dimmer than the last, and each fading away over SPLASH_FADE_US.
#define SPLASH_SPREAD_US 70000
#define SPLASH_FADE_US 400000
// How bright the splash is where the drop lands, and how much of that each
// row further out gets (out of 256).
#define SPLASH_PEAK 255
#define SPLASH_FALLOFF 140

bool Icicles::step() {
    //
    // The splashes go by the clock. The Animator gives us the time of each
    // frame; without one, count steps.
    if (nowUs != 0) {
        clockUs = elapsedUs();
    } else {
        clockUs += 1000000 / (fps ? fps : 30);
    }

    canvas->clear();
    for (uint i = 0; i < numIcicles; i++) {
        icicles[i]->step();
        if (icicles[i]->drip->justLanded && splashReach > 0) {
            icicles[i]->splashUs = clockUs;
            icicles[i]->splashing = true;
        }
    }

    //
    // Splashes go on top of everything, so a drop falling through one in the
    // next row isn't hidden by it.
    for (uint i = 0; i < numIcicles; i++) {
        if (icicles[i]->splashing) {
            drawSplash(icicles[i]);
        }
    }
    return true;
}

void Icicles::drawSplash(Icicle* icicle) {
    uint64_t t = clockUs - icicle->splashUs;
    if (t >= (uint64_t)splashReach * SPLASH_SPREAD_US + SPLASH_FADE_US) {
        icicle->splashing = false;
        return;
    }
    uint32_t peak = SPLASH_PEAK;
    for (uint d = 0; d <= splashReach; d++) {
        uint64_t startUs = (uint64_t)d * SPLASH_SPREAD_US;
        if (t < startUs) {
            break;
        }
        uint64_t age = t - startUs;
        if (age < SPLASH_FADE_US) {
            //
            // Fade out on a curve: quick at first, then gently.
            uint32_t left = (uint32_t)((SPLASH_FADE_US - age) * 255 /
                                       SPLASH_FADE_US);
            uint8_t level = (uint8_t)(peak * left * left / (255 * 255));
            int row = (int)icicle->pos;
            glow(row - (int)d, level);
            if (d > 0) {
                glow(row + (int)d, level);
            }
        }
        peak = peak * SPLASH_FALLOFF / 256;
    }
}

void Icicles::glow(int across, uint8_t level) {
    if (level == 0 || across < 0) {
        return;
    }
    Icicle* icicle = icicles[0];
    int along = (int)bottomFor(across);
    int x, y;
    switch (icicle->direction) {
        case LEFT:
            x = along;
            y = across;
            break;
        case DOWN:
            x = across;
            y = along;
            break;
        default:
            return;
    }
    if (x >= (int)canvas->getWidth() || y >= (int)canvas->getHeight()) {
        return;
    }
    RGB c = colorMap->getColor(0);
    c.nscale8_video(level);
    //
    // Never darken what's already there.
    const RGB& was = canvas->get(x, y);
    c.r = c.r > was.r ? c.r : was.r;
    c.g = c.g > was.g ? c.g : was.g;
    c.b = c.b > was.b ? c.b : was.b;
    canvas->set(x, y, c);
}

uint Icicles::bottomFor(int row) {
    if (bottoms != nullptr && row >= 0 && (uint)row < numBottoms) {
        return bottoms[row];
    }
    return defaultBottom;
}

void Icicles::setBottom(uint bottom) {
    defaultBottom = bottom;
    for (uint i = 0; i < numIcicles; i++) {
        icicles[i]->drip->setBottom(bottomFor(icicles[i]->pos));
    }
}

void Icicles::setBottoms(const uint16_t* bottoms, uint count) {
    this->bottoms = bottoms;
    numBottoms = count;
    setBottom(defaultBottom);
}
