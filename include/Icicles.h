#ifndef ICICLES_H
#define ICICLES_H
#pragma once

#include "Animation.h"
#include "Canvas.h"
#include "Direction.h"
#include "colorutils.h"

#define MAX_SPEED 3.0
enum DripState {
    DRIPPING,
    FALLING,
};

class Drip : public Animation {
    friend class Icicle;
    friend class Icicles;

    uint pos;

    /// @brief The position of the drip.
    int dp;

    /// @brief The length of the icicle the drip is coming from.
    int length;

    /// @brief The length of the tail of the drip while it's falling.
    int tailLen;

    /// @brief The direction the drip is moving.
    Direction direction;

    DripState state;

    float speed;

    /// @brief Where the drip lands: how many pixels from the end it falls
    /// towards. 0 is the very end of the strip.
    int bottom = 0;

    /// @brief Whether this fall has reached the bottom yet, and whether it
    /// did on the latest step.
    bool landed = false;
    bool justLanded = false;

   public:
    /// @brief Constructor for a drip animation.
    /// @param canvas The canvas where we'll be drawing.
    /// @param pos The position (row or column) to draw in.
    /// @param length The length of the drip.
    /// @param direction The direction the drip is moving.
    Drip(Canvas* canvas, ColorMap* colorMap, uint pos, uint length,
         uint tailLen, Direction direction);

    /// @brief Initializes the animation.
    void init() override;

    void setPos(uint pos);

    /// @brief Sets where the drip lands, in pixels from the end it falls
    /// towards. It disappears there instead of running off the end. Only
    /// drips falling LEFT or DOWN (towards pixel 0) land and splash.
    void setBottom(int bottom) { this->bottom = bottom; }

    /// @brief Steps the animation forward one frame.
    /// @return True if the animation is still running, false if it's done.
    bool step() override;
};

class Icicle : public Animation {
    friend class Icicles;

    /// @brief The column or row that we'll be animating
    uint pos;

    /// @brief The length of the icicle.
    uint length;

    /// @brief The direction the icicle is facing, and the direction of gravity.
    Direction direction = LEFT;

    Drip* drip;

    /// @brief When this icicle's latest drop landed, for its splash, and
    /// whether that splash is still going.
    uint64_t splashUs = 0;
    bool splashing = false;

   public:
    /// @brief Constructor for an icicle animation.
    /// @param canvas The canvas where we'll be drawing.
    /// @param pos The column to draw in.
    /// @param length The length of the icicle.
    /// @param color The brightest color of the icicle.
    Icicle(Canvas* canvas, ColorMap* colorMap, uint pos, uint length,
           Direction direction, RGB color = RGB::White);
    ~Icicle();
    Icicle(const Icicle&) = delete;
    Icicle& operator=(const Icicle&) = delete;

    void setPos(uint pos);

    void init() override;

    /// @brief Steps the animation forward one frame.
    /// @return True if the animation is still running, false if it's done.
    bool step() override;
};

class Icicles : public Animation {
    /// @brief The number of icicles to draw.
    uint numIcicles;

    /// @brief The array of icicles.
    Icicle** icicles;

    /// @brief Where the drops land on each row (or column), in pixels from
    /// the end they fall towards, and how many entries that has. Rows past
    /// the end of the table use defaultBottom. Belongs to the caller.
    const uint16_t* bottoms = nullptr;
    uint numBottoms = 0;
    uint defaultBottom = 0;

    /// @brief How many rows to each side a splash reaches. 0 turns splashes
    /// off.
    uint splashReach = 3;

    /// @brief Our own clock, for the splashes, in case nobody gives us one.
    uint64_t clockUs = 0;

    uint bottomFor(int row);
    void drawSplash(Icicle* icicle);
    void glow(int across, uint8_t level);

   public:
    /// @brief Constructor for an icicles animation.
    /// @param canvas The canvas where we'll be drawing.
    /// @param numIcicles The number of icicles to draw.
    /// @param length The base length of the icicles, we'll randomize a bit.
    /// @param color The brightest color of the icicles.
    Icicles(Canvas* canvas, ColorMap* colorMap, uint numIcicles, uint length,
            RGB color);

    /// @brief Destructor for the icicles animation.
    ~Icicles();
    Icicles(const Icicles&) = delete;
    Icicles& operator=(const Icicles&) = delete;

    void init() override;

    bool step() override;

    /// @brief Sets where the drops land on every row: this many pixels up
    /// from the end they fall towards (pixel 0 of each strand on a tree).
    void setBottom(uint bottom);

    /// @brief Sets where the drops land row by row, for a tree whose strands
    /// meet the ground at different heights. bottoms[row] is that row's
    /// landing pixel, counted from the end the drops fall towards; rows from
    /// count on use the setBottom() value. The table stays yours and has to
    /// outlive the animation.
    void setBottoms(const uint16_t* bottoms, uint count);

    /// @brief How many rows to each side a drop's splash spreads, fading as
    /// it goes. 0 turns splashes off. The default is 3.
    void setSplashReach(uint reach) { splashReach = reach; }
};
#endif