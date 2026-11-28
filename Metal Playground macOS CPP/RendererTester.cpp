//
//  RendererTester.cpp
//  Metal Playground
//
//  Created by Rayner Tan on 17/10/26.
//

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <vector>
#include "RendererTester.hpp"
#include "ii_random.h"

void testDrawAnimations(Renderer *ren)
{
    const float time = ren->readTime();
    const float wave1   = std::sin(time * 1.5f) * 300.0f;
    const float wave2   = std::cos(time * 0.8f) * 200.0f;
    const float wave3   = std::sin(time * 3.2f) * 100.0f;
    const float circleX = std::sin(time * 2.0f) * 256.0f;
    const float circleY = std::cos(time * 1.0f) * 128.0f;

    ren->drawSprite(
        "player_2",
        wave1,
        wave2,
        256.0f + wave3,
        256.0f + wave3,
        simd_float4{1.0f, 1.0f, 1.0f, 1.0f}
    );

    ren->drawEntityCircle(
        circleX,
        circleY,
        128.0f + std::sin(time * 4.0f) * 64.0f,
        simd_float4{1.0f, 0.3f, 0.5f, 1.0f}
    );

    ren->drawSprite(
        "player_2",
        -circleX,
        -circleY,
        128.0f,
        128.0f,
        simd_float4{1.0f, 1.0f, 1.0f, 1.0f}
    );

    const float textYOffset = std::sin(time * 1.2f) * 40.0f;
    ren->drawText(
        "Dynamic Text\nis Alive!",
        -200.0f,
        300.0f + textYOffset,
        64.0f + std::sin(time * 2.5f) * 8.0f,
        simd_float4{1.0f, 0.8f, 0.2f, 1.0f}
    );

    ren->drawText(
        "Another Test",
        -150.0f,
        -50.0f,
        48.0f,
        simd_float4{1.0f, 0.0f, 1.0f, 1.0f}
    );

    const float scrollOffset = std::sin(time * 0.5f) * 150.0f;

    ren->drawText(
        "This is a much\nLonger test of a block\nOf text here and there\nAnother line here\nAnother line there\n  Here's one with 2 spaces before",
        -600.0f + scrollOffset,
        600.0f,
        96.0f,
        simd_float4{0.1f, 1.0f, 0.5f, 1.0f}
    );

    ren->drawEntityCircle(
        std::sin(time * 0.7f) * 600.0f,
        std::cos(time * 0.9f) * 500.0f,
        64.0f,
        simd_float4{0.0f, 0.5f, 0.5f, 1.0f}
    );

    ren->drawText(
        "This is a much\nLonger test of a block\nOf text here and there\nAnother line here\nAnother line there\n  Here's one with 2 spaces before",
        -900.0f - scrollOffset,
        100.0f,
        96.0f,
        simd_float4{0.1f, 1.0f, 0.5f, 1.0f}
    );
}

void testDrawSprites(Renderer *ren)
{
    const float time = ren->readTime();

    // For test: oscillate count between 0 and testMaxCount
    const float testMaxCount = 100.0f;
    const int testCount = std::min(static_cast<int>((std::sin(time * 2.0f) + 1.0f) / 2.0f * testMaxCount), 5000 - 1);

    simd_float4 color = {};
    const float radius = static_cast<float>(ren->readScreenSize().width) / 3.0f;
    for (int i = 0; i < testCount; ++i) {
        const float angle = time + static_cast<float>(i) * (2.0f * static_cast<float>(M_PI) / static_cast<float>(testCount));
        color.x = 0.5f + 0.5f * std::sin(angle);
        color.y = 0.5f + 0.5f * std::cos(angle);
        color.z = 0.5f + 0.5f * std::sin(angle * 0.5f);
        color.w = 1.0f;

        ren->drawSprite(
            "Circle_White",
            std::cos(angle) * radius,
            std::sin(angle) * radius,
            100.0f + 100.0f * std::sin(angle),
            100.0f + 100.0f * std::sin(angle),
            color,
            angle * 2.0f
        );
    }

    { // Test anything static here, adds to last instance count
        const char* spriteName = "player_1";
        ren->drawSprite(spriteName, 100.0f, 100.0f, 256.0f, 256.0f, simd_float4{1.0f, 1.0f, 1.0f, 1.0f});
    }
}

void testDrawEntitiesStressTest(Renderer *ren)
{
    const int circleCount = 125000;
    RNG rng = {U32(ren->readTime() * 1000000)};
    simd_float4 color = {};
    const CGSize screenSize = ren->readScreenSize();

    for (int iCircle = 0; iCircle < circleCount; ++iCircle) {
        const float x = RandomRangeF32(&rng, -screenSize.width, screenSize.width);
        const float y = RandomRangeF32(&rng, -screenSize.height, screenSize.height);
        const float radius = RandomRangeF32(&rng, 5.0f, 25.0f);

        color.x = RandomF01(&rng);
        color.y = RandomF01(&rng);
        color.z = RandomF01(&rng);
        color.w = 1.0f;

        ren->drawEntityCircle(x, y, radius, color);
    }
}

void testDrawEntitiesShapes(Renderer *ren)
{
//    ren->drawEntityCircle(0.0f, 0.0f, 800.0f, 255, 255, 255, 64);
//    ren->drawEntityCircle(0.0f, 0.0f, 512.0f, 0, 255, 255, 64);
//    ren->drawEntityCircle(0.0f, 0.0f, 256.0f, 255, 0, 255, 64);
//    ren->drawEntityCircle(256.0f, 256.0f, 128.0f, 255, 0, 0, 64);
//    ren->drawEntityCircle(0.0f, 0.0f, 128.0f, 0, 255, 0, 64);
    ren->drawEntityCircle(-256.0f, -256.0f, 128.0f, 0, 255, 255, 64);
    ren->drawEntityLine(-800.0f, -600.0f, 800.0f, 600.0f, 10.0f, 200, 100, 0, 128);
    ren->drawEntityRectLines(0.0f, 0.0f, 800.0f, 600.0f, 48.0f, 0, 255, 255, 255);
    ren->drawEntityRect(0.0f, 0.0f, 800.0f, 600.0f, 255, 0, 0, 64);
//    ren->drawEntityRect(-800.0f, -600.0f, 800.0f, 600.0f, 255, 0, 0, 64);
//    ren->drawEntityRect(0.0f, 0.0f, 24.0f, 600.0f, 255, 0, 0, 64);
//    ren->drawEntityRect(0.0f, 0.0f, 128.0f, 196.0f, 0, 255, 0, 128);
//    ren->drawEntityRect(-800.0f, -600.0f, 800.0f, 600.0f, 128, 255, 0, 128);
//    ren->drawEntityRect(-800.0f, -600.0f, 1600.0f, 1200.0f, 0, 255, 255, 32);
    ren->drawEntityRoundedRect(0.0f, 0.0f, 800.0f, 600.0f, 100.0f, 0, 0, 255, 255);
    ren->drawEntityRoundedRect(0.0f, 0.0f, 800.0f, 100.0f, 100.0f, 0, 255, 255, 255);
//    ren->drawEntityCircle(100.0f, 100.0f, 100.0f, 255, 0, 0, 128);
//    ren->drawEntityRect(-600.0f, -600.0f, 1200.0f, 1200.0f, 255, 0, 255, 255);
//    ren->drawEntityCircle(0.0f, 0.0f, 600.0f, 255, 255, 255, 255);
    ren->drawEntityCircleLines(0.0f, 0.0f, 600.0f, 48.0f, 255, 0, 255, 128);
    ren->drawEntityRect(-600.0f, -600.0f, 48.0f, 1200.0f, 0, 255, 0, 128);
}

void testDrawTextWithBounds(Renderer *ren)
{
    static TextMesh boundsCenterMesh;
    static std::time_t boundsLastTimestampSec = -1;
    static TextMesh greetingTextMesh;

    // 1. Rebuild the center label only when the integer second changes
    const std::time_t currentSec = std::time(nullptr);
    if (boundsLastTimestampSec == -1) {
        char text[256];
        std::snprintf(text, sizeof(text), "Hello, SDF\nWorld!\n\n%ld", static_cast<long>(currentSec));
        boundsCenterMesh = ren->makeTextMesh(text);
        boundsLastTimestampSec = currentSec;
    } else if (currentSec != boundsLastTimestampSec) {
        boundsLastTimestampSec = currentSec;
        char text[256];
        std::snprintf(text, sizeof(text), "Hello, SDF\nWorld!\n\n%ld", static_cast<long>(currentSec));
        ren->updateTextMesh(boundsCenterMesh, text);
    }

    // 2. Build the static label once
    if (greetingTextMesh.isEmpty()) {
        greetingTextMesh = ren->makeTextMesh("HELLO       AGAIN!!! +_=-)(*&^%$#@\\}{[]/?.,><|;:'\"`~");
    }

    // 3. Draw center text + bounding shapes using O(1) cached bounds
    if (!boundsCenterMesh.isEmpty()) {
        const float fontSize = 96.0f;
        const auto textBounds = boundsCenterMesh.measureBounds(fontSize);
        const float halfWidth = textBounds.first * 0.5f;
        const float halfHeight = textBounds.second * 0.5f;

        ren->drawEntityCircle(
            -halfWidth,
            halfHeight,
            16.0f,
            simd_float4{1.0f, 1.0f, 1.0f, 1.0f}
        );
        ren->drawEntityRect(
            -halfWidth,
            -halfHeight,
            textBounds.first,
            textBounds.second,
            simd_float4{0.0f, 1.0f, 1.0f, 0.25f}
        );

        const simd_float4 color = {0.9f, 0.9f, 0.1f, 1.0f}; // Yellow
        ren->drawText(
            boundsCenterMesh,
            -halfWidth,
            halfHeight,
            fontSize,
            color
        );
    }

    // 4. Draw static bottom-right label
    if (!greetingTextMesh.isEmpty()) {
        const float fontSize = 48.0f;
        const auto textBounds = greetingTextMesh.measureBounds(fontSize);
        const CGSize screenSize = ren->readScreenSize();
        ren->drawText(
            greetingTextMesh,
            static_cast<float>(screenSize.width / 2.0) - textBounds.first,
            static_cast<float>(-screenSize.height / 2.0) + textBounds.second,
            fontSize,
            simd_float4{0.3f, 0.2f, 0.7f, 1.0f}
        );
    }
}

void testDrawTextHeavy(Renderer *ren)
{
    const int xRepeat = 240;
    const int yRepeat = 240;

    static std::vector<TextMesh> gridTextMeshes;
    static TextMesh centerTextMesh;
    static std::time_t lastTimestampSec = -1;

    // 1. Build all static grid meshes once
    if (gridTextMeshes.empty()) {
        gridTextMeshes.reserve(xRepeat * yRepeat);
        char buf[128];
        for (int x = 0; x < xRepeat; ++x) {
            for (int y = 0; y < yRepeat; ++y) {
                std::snprintf(buf, sizeof(buf), "I'M %d, %d A LONG TEXT HERE AND THERE", x, y);
                gridTextMeshes.push_back(ren->makeTextMesh(buf));
            }
        }
    }

    // 2. Rebuild the center label only when the integer second ticks over
    const std::time_t currentSec = std::time(nullptr);
    if (lastTimestampSec == -1) {
        char text[256];
        std::snprintf(text, sizeof(text), "Hello, SDF\nWorld!\n\n%ld", static_cast<long>(currentSec));
        centerTextMesh = ren->makeTextMesh(text);
        lastTimestampSec = currentSec;
    } else if (currentSec != lastTimestampSec) {
        lastTimestampSec = currentSec;
        char text[256];
        std::snprintf(text, sizeof(text), "Hello, SDF\nWorld!\n\n%ld", static_cast<long>(currentSec));
        ren->updateTextMesh(centerTextMesh, text);
    }

    // 3. Draw center text + bounding shapes using O(1) cached bounds
    if (!centerTextMesh.isEmpty()) {
        const float fontSize = 96.0f;
        const auto textBounds = centerTextMesh.measureBounds(fontSize);
        const float halfWidth = textBounds.first * 0.5f;
        const float halfHeight = textBounds.second * 0.5f;

        ren->drawEntityCircle(
            -halfWidth,
            halfHeight,
            16.0f,
            simd_float4{1.0f, 1.0f, 1.0f, 1.0f}
        );
        ren->drawEntityRect(
            -halfWidth,
            -halfHeight,
            textBounds.first,
            textBounds.second,
            simd_float4{0.0f, 1.0f, 1.0f, 0.25f}
        );

        const simd_float4 color = {0.9f, 0.9f, 0.1f, 1.0f}; // Yellow
        ren->drawText(
            centerTextMesh,
            -halfWidth,
            halfHeight,
            fontSize,
            color
        );
    }

    // 4. Draw all cached grid meshes with per-frame animated position & color
    const float time = ren->readTime();
    const CGSize screenSize = ren->readScreenSize();
    const float screenWidth = static_cast<float>(screenSize.width);
    const float screenHeight = static_cast<float>(screenSize.height);
    const float stepX = screenWidth / static_cast<float>(xRepeat);
    const float stepY = screenHeight / static_cast<float>(yRepeat);
    const float baseX = 20.0f - screenWidth * 0.5f;
    const float baseY = -20.0f + screenHeight * 0.5f;

    int meshIndex = 0;
    for (int x = 0; x < xRepeat; ++x) {
        const float fx = static_cast<float>(x);
        const float offsetX = stepX * fx;
        const float r = 0.3f + std::sin(fx);

        for (int y = 0; y < yRepeat; ++y) {
            const float fy = static_cast<float>(y);
            const float offsetY = stepY * fy;

            const float posX = baseX + offsetX + std::cos(time * 15.0f + fy) * 4.0f;
            const float posY = baseY - offsetY + std::sin(time * 10.0f + fx) * 8.0f;
            const float g = 0.2f + std::sin(time * static_cast<float>(x + y));
            const float b = 0.7f + std::cos(fy);

            ren->drawText(
                gridTextMeshes[meshIndex],
                posX,
                posY,
                16.0f,
                simd_float4{r, g, b, 1.0f}
            );
            meshIndex += 1;
        }
    }
}

void testUpdateGameState(Renderer *ren)
{
    testDrawEntitiesStressTest(ren);
//    testDrawEntitiesShapes(ren);
    testDrawSprites(ren);
//    testDrawTextWithBounds(ren);
    testDrawAnimations(ren);
//    testDrawTextHeavy(ren);
}
