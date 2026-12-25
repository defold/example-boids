// Copyright 2020-2026 The Defold Foundation
// Copyright 2014-2020 King
// Copyright 2009-2014 Ragnar Svensson, Christian Murray
// Licensed under the Defold License version 1.0 (the "License"); you may not use
// this file except in compliance with the License.
//
// You may obtain a copy of the License, together with FAQs at
// https://www.defold.com/license
//
// Unless required by applicable law or agreed to in writing, software distributed
// under the License is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
// CONDITIONS OF ANY KIND, either express or implied. See the License for the
// specific language governing permissions and limitations under the License.

#ifndef BOIDS_ROTATION_H
#define BOIDS_ROTATION_H

#include <math.h>
#include <float.h>
#include <dmsdk/datastore/datastore.h>
#include <dmsdk/dlib/vmath.h>

namespace Boids
{
    // Heading is a unit vector. Keep +Z forward and the same upright frame as yaw followed by pitch.
    static inline dmVMath::Quat Rotation(const DataStoreVector3& heading)
    {
        const float horizontal_length_squared = heading.m_Values[0] * heading.m_Values[0] +
                                                heading.m_Values[2] * heading.m_Values[2];
        if (horizontal_length_squared < FLT_MIN)
        {
            // At the pole, retain atan2's signed-zero convention and handle underflow in X/Z.
            const float yaw   = atan2f(heading.m_Values[0], heading.m_Values[2]);
            const float pitch = -asinf(fmaxf(-1, fminf(heading.m_Values[1], 1)));
            return dmVMath::Quat::rotationY(yaw) * dmVMath::Quat::rotationX(pitch);
        }

        // Half-angle identities avoid inverse trigonometry and the generic matrix conversion.
        const float x = heading.m_Values[0];
        const float y = heading.m_Values[1];
        const float z = heading.m_Values[2];

        const float horizontal_length = sqrtf(horizontal_length_squared);
        const float cos_half_pitch    = sqrtf(0.5f * (1.0f + horizontal_length));
        const float sin_half_pitch    = -y / (2.0f * cos_half_pitch);

        // Use the larger yaw component so backward headings do not subtract nearly equal values.
        const float yaw_scale = 1.0f / sqrtf(2.0f * horizontal_length * (horizontal_length + fabsf(z)));
        float       cos_half_yaw;
        float       sin_half_yaw;

        if (z >= 0)
        {
            cos_half_yaw = (horizontal_length + z) * yaw_scale;
            sin_half_yaw = x * yaw_scale;
        }
        else
        {
            cos_half_yaw = fabsf(x) * yaw_scale;
            sin_half_yaw = copysignf((horizontal_length - z) * yaw_scale, x);
        }

        return dmVMath::Quat(cos_half_yaw * sin_half_pitch,
                             sin_half_yaw * cos_half_pitch,
                             -sin_half_yaw * sin_half_pitch,
                             cos_half_yaw * cos_half_pitch);
    }

} // namespace Boids

#endif
