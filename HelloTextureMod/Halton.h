//*********************************************************
//
// Copyright (c) Microsoft. All rights reserved.
// This code is licensed under the MIT License (MIT).
// THIS CODE IS PROVIDED *AS IS* WITHOUT WARRANTY OF
// ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING ANY
// IMPLIED WARRANTIES OF FITNESS FOR A PARTICULAR
// PURPOSE, MERCHANTABILITY, OR NON-INFRINGEMENT.
//
//*********************************************************

#pragma once

#include <cstdint>

namespace Halton
{
    constexpr uint32_t JitterCycleLength = 32;

    inline float RadicalInverse(uint32_t index, uint32_t base)
    {
        float result = 0.0f;
        float invBase = 1.0f / static_cast<float>(base);
        float invBaseN = invBase;

        while (index > 0)
        {
            const uint32_t digit = index % base;
            result += static_cast<float>(digit) * invBaseN;
            index /= base;
            invBaseN *= invBase;
        }

        return result;
    }

    struct JitterPixels
    {
        float x;
        float y;
    };

    // Standard Halton(2, 3) sequence over a 32-frame cycle.
    // Returns pixel-space offsets in [-0.5, 0.5].
    inline JitterPixels GetHalton32JitterPixels(uint64_t frameIndex)
    {
        const uint32_t index = static_cast<uint32_t>(frameIndex % JitterCycleLength) + 1;
        return {
            RadicalInverse(index, 2) - 0.5f,
            RadicalInverse(index, 3) - 0.5f
        };
    }
}
