#ifndef SOKOBAN_BACKGROUND_ISLAND_WATERFALL_GLSL
#define SOKOBAN_BACKGROUND_ISLAND_WATERFALL_GLSL

// The falling water of a waterfall off a background island
// (BackgroundIslands.hpp) is particles and nothing else: there is no model
// of it and nothing is kept from frame to frame. Each particle is two
// triangles, and where it is, how large and how faint is worked out from
// the effect clock and its own number alone, so the same moment always
// shows the same water. The pond it pours from is a model, drawn with the
// island; the fall begins where that model's water ends.
//
// The first particle is the sheet, the unbroken body of the fall from the
// lip down, which stays where it is while its water runs through it. Then
// come the streaks that slide down over the sheet, the drops thrown clear
// of it, and the mist the last of it turns into.

// How many particles a fall is drawn as. BackgroundIslands.hpp has the same
// number, for the draw.
const int backgroundIslandWaterfallParticles = 80;
// After the sheet; the rest are mist.
const int backgroundIslandWaterfallStreaks = 40;
const int backgroundIslandWaterfallDrops = 20;

// What a particle is, as its vertex shader tells its fragment shader.
const float backgroundIslandWaterfallSheet = 0.0;
const float backgroundIslandWaterfallStreak = 1.0;
const float backgroundIslandWaterfallDrop = 2.0;
const float backgroundIslandWaterfallMist = 3.0;

// What falls: BackgroundIslandLiquid in BackgroundIslands.hpp, by the same
// numbers. Lava gives its own light; the others are lit.
const int backgroundIslandLiquidWater = 0;
const int backgroundIslandLiquidLava = 1;
const int backgroundIslandLiquidBogWater = 2;
const int backgroundIslandLiquidJungleWater = 3;

// Water leaves the lip at this speed, in the model's tiles a second, and
// gathers this much more each second. Both are slower than the world's: the
// islands are large and far, and a fall that took a second would read as a
// small thing near by.
const float backgroundIslandWaterfallStartSpeed = 1.1;
const float backgroundIslandWaterfallGravity = 2.2;

// How long water has been falling when it is `down` below the lip.
float backgroundIslandWaterfallSeconds(float down)
{
    return (-backgroundIslandWaterfallStartSpeed +
        sqrt(backgroundIslandWaterfallStartSpeed * backgroundIslandWaterfallStartSpeed +
            2.0 * backgroundIslandWaterfallGravity * max(down, 0.0))) /
        backgroundIslandWaterfallGravity;
}

#endif
