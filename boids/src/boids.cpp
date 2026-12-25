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

#include "boids.h"

#include <math.h>
#include <string.h>
#include <dmsdk/dlib/hash.h>

namespace Boids
{
    // The reef reaches 28.05. At maximum size a fish including tail motion fits within 1.8 units.
    static const float MIN_FISH_Y = 30.0f;

    static const dmhash_t UPDATE_EVENT = dmHashString64("boids.update");

    static const dmhash_t UPDATE_FUNCTIONS[][2] =
    {
        { dmHashString64("boids.gold.cells"),   dmHashString64("boids.gold")   },
        { dmHashString64("boids.silver.cells"), dmHashString64("boids.silver") }
    };

    static void BuildSchoolCells(HDataStoreQuery query, uint32_t first, uint32_t num_rows, void* context);
    static void SteerSchool(HDataStoreQuery query, uint32_t first, uint32_t num_rows, void* context);

    DataStoreVector3 Vector(float x, float y, float z)
    {
        return DataStoreVector3 { { x, y, z } };
    }

    static DataStoreVector3 Add(const DataStoreVector3& a, const DataStoreVector3& b)
    {
        return Vector(a.m_Values[0] + b.m_Values[0], a.m_Values[1] + b.m_Values[1], a.m_Values[2] + b.m_Values[2]);
    }

    static DataStoreVector3 Sub(const DataStoreVector3& a, const DataStoreVector3& b)
    {
        return Vector(a.m_Values[0] - b.m_Values[0], a.m_Values[1] - b.m_Values[1], a.m_Values[2] - b.m_Values[2]);
    }

    static DataStoreVector3 Mul(const DataStoreVector3& a, float s)
    {
        return Vector(a.m_Values[0] * s, a.m_Values[1] * s, a.m_Values[2] * s);
    }

    static float LengthSquared(const DataStoreVector3& a)
    {
        return a.m_Values[0] * a.m_Values[0] + a.m_Values[1] * a.m_Values[1] + a.m_Values[2] * a.m_Values[2];
    }

    static DataStoreVector3 Normalize(const DataStoreVector3& value, const DataStoreVector3& fallback)
    {
        float length2 = LengthSquared(value);
        return length2 > 1e-12f ? Mul(value, 1.0f / sqrtf(length2)) : fallback;
    }

    // Small steering corrections taper to zero. Larger ones saturate at unit length.
    static DataStoreVector3 SteeringDirection(const DataStoreVector3& delta, float full_strength)
    {
        return Mul(delta, 1.0f / sqrtf(fmaxf(LengthSquared(delta), full_strength * full_strength)));
    }

    static uint32_t Mix(uint32_t value)
    {
        value ^= value >> 16;
        value *= 0x7feb352du;
        value ^= value >> 15;
        value *= 0x846ca68bu;
        return value ^ (value >> 16);
    }

    static float Random(uint32_t* state)
    {
        *state = Mix(*state + 0x9e3779b9u);
        return (float)(*state >> 8) * (1.0f / 16777216.0f);
    }

    template <typename T>
    static void Resize(dmArray<T>& values, uint32_t count)
    {
        if (count > values.Capacity())
        {
            values.SetCapacity((count + 4095) & ~4095u);
        }

        values.SetSize(count);
    }

    static bool CreateSchool(World* world, uint32_t index)
    {
        School*     school = &world->m_Schools[index];
        const char* name   = index ? "silver_school" : "gold_school";

        school->m_World = world;
        school->m_Type  = dmHashString64(name);

        dmhash_t tags[] =
        {
            dmHashString64("boid"),
            school->m_Type
        };

        DataStoreFieldDesc fields[] =
        {
            { .m_Field = dmHashString64("position"), .m_Type = DATASTORE_TYPE_VECTOR3, .m_Offset = offsetof(Row, m_Position) },
            { .m_Field = dmHashString64("heading"),  .m_Type = DATASTORE_TYPE_VECTOR3, .m_Offset = offsetof(Row, m_Heading)  }
        };

        DataStoreTableDesc table =
        {
            .m_Type       = school->m_Type,
            .m_Tags       = tags,
            .m_TagCount   = 2,
            .m_Fields     = fields,
            .m_FieldCount = 2,
            .m_RowStride  = sizeof(Row)
        };

        if (DataStoreTableAdd(world->m_Store, &table) != DATASTORE_RESULT_OK)
        {
            return false;
        }

        world->m_Tables[world->m_TableCount++] = table.m_Type;

        // Both school tags select the native Row layout. Each job owns a disjoint range.
        DataStoreQueryDesc query =
        {
            .m_Items        = { DataStoreTag("boid"), DataStoreTag(name) },
            .m_GroupIds     = &world->m_Group,
            .m_GroupIdCount = 1,
            .m_Flags        = DATASTORE_ROW_MUTABLE
        };

        if (DataStoreQueryCreate(world->m_Store, &query, &school->m_Query) != DATASTORE_RESULT_OK)
        {
            return false;
        }

        school->m_Settings =
        {
            .m_CellSize         = 8.0f,
            .m_Alignment        = 1.5f,
            .m_Separation       = 1.0f,
            .m_SeparationRadius = 1.0f,
            .m_Cohesion         = 1.0f,
            .m_Attraction       = 2.0f,
            .m_Speed            = 25.0f,
            .m_AvoidRadius      = index ? 25.0f : 30.0f
        };

        return true;
    }

    static bool CreateActors(World* world, const char* tag, uint32_t count, DataStoreVector3* positions)
    {
        dmhash_t hash = dmHashString64(tag);

        DataStoreFieldDesc position =
        {
            .m_Field = dmHashString64("position"),
            .m_Type  = DATASTORE_TYPE_VECTOR3
        };

        DataStoreTableDesc table =
        {
            .m_Type       = hash,
            .m_Tags       = &hash,
            .m_TagCount   = 1,
            .m_Fields     = &position,
            .m_FieldCount = 1,
            .m_RowStride  = sizeof(DataStoreVector3)
        };

        // The views borrow the world's fixed arrays. AnimateActors writes them between schedules.
        if (DataStoreTableAddView(world->m_Store, &table, positions, count, count, 0, 0) != DATASTORE_RESULT_OK)
        {
            return false;
        }

        world->m_Tables[world->m_TableCount++] = table.m_Type;

        return true;
    }

    World* Create(HDataStoreContext store, DataStoreId group, uint32_t seed, uint8_t workers)
    {
        World* world = new World();
        world->m_Seed     = seed;
        world->m_Store    = store;
        world->m_Group    = group;
        world->m_Cohesion = true;

        JobSystemCreateParams jobs =
        {
            .m_ThreadNamePrefix = "boids",
            .m_ThreadCount      = workers
        };

        world->m_Jobs       = JobSystemCreate(&jobs);
        jobs.m_ThreadCount  = 0;
        world->m_SerialJobs = JobSystemCreate(&jobs);

        AnimateActors(world, 0.0f);
        if (!CreateSchool(world, 0) ||
            !CreateSchool(world, 1) ||
            !CreateActors(world, "target",   2, world->m_Targets) ||
            !CreateActors(world, "obstacle", 1, &world->m_Obstacle))
        {
            Destroy(world);
            return 0;
        }

        DataStoreEventDesc event =
        {
            .m_Name = UPDATE_EVENT
        };

        if (DataStoreEventAdd(store, &event) != DATASTORE_RESULT_OK)
        {
            Destroy(world);
            return 0;
        }

        world->m_EventRegistered = true;

        uint32_t rows_per_job = workers > 2 ? 4096 : 0;
        for (uint32_t s = 0; s < 2; ++s)
        {
            School* school = &world->m_Schools[s];

            // One job builds the shared index. Steering jobs only read it.
            DataStoreSystemDesc functions[] =
            {
                {
                    .m_Name       = UPDATE_FUNCTIONS[s][0],
                    .m_DependsOn  = { UPDATE_EVENT },
                    .m_Query      = school->m_Query,
                    .m_Process    = BuildSchoolCells,
                    .m_Context    = school
                },
                {
                    .m_Name       = UPDATE_FUNCTIONS[s][1],
                    .m_DependsOn  = { UPDATE_FUNCTIONS[s][0] },
                    .m_Query      = school->m_Query,
                    .m_Process    = SteerSchool,
                    .m_Context    = school,
                    .m_RowsPerJob = rows_per_job
                }
            };

            for (uint32_t phase = 0; phase < 2; ++phase)
            {
                if (DataStoreFunctionAdd(store, &functions[phase]) != DATASTORE_RESULT_OK)
                {
                    Destroy(world);
                    return 0;
                }

                ++world->m_FunctionCount;
            }
        }

        return world;
    }

    void Destroy(World* world)
    {
        // Step is synchronous: no query reservation or job survives a public call.
        for (uint32_t i = 0; i < world->m_FunctionCount; ++i)
        {
            DataStoreFunctionRemove(world->m_Store, UPDATE_FUNCTIONS[i / 2][i % 2]);
        }

        if (world->m_EventRegistered)
        {
            DataStoreEventRemove(world->m_Store, UPDATE_EVENT);
        }

        JobSystemDestroy(world->m_Jobs);
        JobSystemDestroy(world->m_SerialJobs);

        for (uint32_t s = 0; s < 2; ++s)
        {
            if (world->m_Schools[s].m_Query)
            {
                DataStoreQueryDestroy(world->m_Schools[s].m_Query);
            }
        }

        // Table removal releases our rows without touching other tables in the same group.
        for (uint32_t i = 0; i < world->m_TableCount; ++i)
        {
            DataStoreTableRemove(world->m_Store, world->m_Tables[i]);
        }

        delete world;
    }

    bool SetPopulation(World* world, uint32_t index, uint32_t count)
    {
        School*  school   = &world->m_Schools[index];
        uint32_t previous = school->m_Ids.Size();
        while (school->m_Ids.Size() > count)
        {
            if (DataStoreRowRemove(world->m_Store, school->m_Ids.Back()) != DATASTORE_RESULT_OK)
            {
                return false;
            }

            school->m_Ids.Pop();
        }

        Resize(school->m_RowCells, count);
        Resize(school->m_Neighbors, count);
        Resize(school->m_Cells, count);
        school->m_Cells.SetSize(0);

        uint32_t capacity = 16;
        while (capacity < count * 2)
        {
            capacity *= 2;
        }

        // Retain spatial-index capacity when reducing the population.
        if (capacity > school->m_Slots.Size())
        {
            Resize(school->m_Slots, capacity);
            Resize(school->m_Offsets, (capacity < 64 ? 64 : capacity) + 1);
        }

        if (count <= previous)
        {
            return true;
        }

        Resize(world->m_SpawnRows, count - previous);
        Resize(school->m_Ids, count);

        // Center the two schools over our reef, 60 units apart.
        DataStoreVector3 center = Vector(index ? -30.0f : 30.0f, 53.0f, 0.0f);
        for (uint32_t i = previous; i < count; ++i)
        {
            uint32_t rng = Mix(world->m_Seed ^ (index * 0x854397edu) ^ i);

            // Sequence the random draws so all compilers give the same heading.
            float hx = Random(&rng) - 0.5f;
            float hy = Random(&rng) - 0.5f;
            float hz = Random(&rng) - 0.5f;

            Row& row = world->m_SpawnRows[i - previous];
            row.m_Heading  = Normalize(Vector(hx, hy, hz), Vector(0, 0, 1));
            row.m_Position = Add(center, Mul(row.m_Heading, 15.0f));
        }

        DataStoreResult result = DataStoreRowCreate(world->m_Store, school->m_Type, world->m_Group, count - previous,
                                                    world->m_SpawnRows.Begin(), school->m_Ids.Begin() + previous);
        if (result != DATASTORE_RESULT_OK)
        {
            school->m_Ids.SetSize(previous);
        }

        return result == DATASTORE_RESULT_OK;
    }

    struct Waypoint
    {
        float            m_Time;
        DataStoreVector3 m_Position;
    };

    // Interpolate a closed path with time-weighted tangents, including across the loop seam.
    // The derivative of the same cubic gives the model's forward direction.
    template <size_t N>
    static DataStoreVector3 FollowPath(const Waypoint (& path)[N], float period, float time, DataStoreVector3* heading)
    {
        float    t = fmodf(time, period);
        uint32_t i = 0;

        while (i + 1 < N && t >= path[i + 1].m_Time)
        {
            ++i;
        }

        const Waypoint& prev = path[(i + N - 1) % N];
        const Waypoint& a    = path[i];
        const Waypoint& b    = path[(i + 1) % N];
        const Waypoint& next = path[(i + 2) % N];

        float duration = (i + 1 == N ? period : b.m_Time) - a.m_Time;
        float before   = a.m_Time - prev.m_Time + (i == 0 ? period : 0);
        float after    = next.m_Time - b.m_Time + (next.m_Time < b.m_Time ? period : 0);
        float u        = (t - a.m_Time) / duration;

        DataStoreVector3 delta     = Sub(b.m_Position, a.m_Position);
        DataStoreVector3 start     = Mul(Sub(b.m_Position, prev.m_Position), duration / (before + duration));
        DataStoreVector3 end       = Mul(Sub(next.m_Position, a.m_Position), duration / (duration + after));
        DataStoreVector3 quadratic = Sub(Sub(Mul(delta, 3), Mul(start, 2)), end);
        DataStoreVector3 cubic     = Sub(Add(start, end), Mul(delta, 2));

        *heading = Normalize(Add(start, Mul(Add(Mul(quadratic, 2), Mul(cubic, 3 * u)), u)), Vector(0, 0, 1));
        return Add(a.m_Position, Mul(Add(start, Mul(Add(quadratic, Mul(cubic, u)), u)), u));
    }

    void AnimateActors(World* world, float time)
    {
        // Original paths for this reef. The targets cross and split, while the shark
        // makes faster passes on a different period so each encounter changes.
        static const Waypoint gold[] =
        {
            {  0, { {  20, 59,   30 } } },
            {  4, { {   6, 60,   -8 } } },
            {  5, { {  16, 59,  -18 } } },
            {  7, { {  60, 58,    0 } } },
            { 12, { { -30, 55,   10 } } },
            { 16, { { -49, 50,   26 } } },
            { 21, { {  -3, 42,   59 } } },
            { 24, { { -41, 42,   48 } } },
            { 29, { { -62, 46,   34 } } },
            { 32, { {   2, 51,   53 } } },
            { 36, { {  49, 56,   22 } } },
            { 41, { {  10, 59,   -6 } } },
            { 45, { { -26, 56,   21 } } },
            { 48, { {   5, 58,   39 } } }
        };

        static const Waypoint silver[] =
        {
            {  0, { {   0, 47,   32 } } },
            {  3, { {   8, 49,   19 } } },
            {  6, { { -28, 54,   27 } } },
            { 10, { { -42, 62,   54 } } },
            { 12, { { -13, 69,   65 } } },
            { 17, { {  42, 71,   37 } } },
            { 21, { {  12, 57,   17 } } },
            { 25, { { -36, 49,   21 } } },
            { 29, { {   4, 51,   49 } } },
            { 33, { {  46, 63,   56 } } },
            { 37, { {  32, 69,   28 } } },
            { 41, { {  -8, 58,   36 } } },
            { 45, { { -38, 48,   62 } } },
            { 48, { { -23, 46,   48 } } }
        };

        static const Waypoint shark[] =
        {
            {  0, { {  12, 43, -138 } } },
            {  3, { { -24, 53,   -8 } } },
            {  6, { {  15, 65,  109 } } },
            {  9, { {  58, 55,   74 } } },
            { 13, { {  36, 45,  -82 } } },
            { 16, { { -22, 61, -106 } } },
            { 21, { { -38, 57,   64 } } },
            { 24, { {   8, 43,  102 } } },
            { 28, { {  62, 60,  -21 } } },
            { 32, { {  14, 70, -100 } } },
            { 36, { { -42, 46,   22 } } },
            { 39, { { -11, 51,   90 } } },
            { 43, { {  54, 65,  -12 } } },
            { 46, { {  46, 51, -119 } } }
        };

        world->m_Targets[0] = FollowPath(gold,   50, time, &world->m_ActorHeadings[0]);
        world->m_Targets[1] = FollowPath(silver, 50, time, &world->m_ActorHeadings[1]);
        world->m_Obstacle   = FollowPath(shark,  48, time, &world->m_ActorHeadings[2]);
    }

    static uint32_t FindSlot(const School* school, int32_t x, int32_t y, int32_t z)
    {
        uint32_t mask = school->m_Slots.Size() - 1;
        uint32_t slot = Mix((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u) & mask;
        while (school->m_Slots[slot])
        {
            const Cell& cell = school->m_Cells[school->m_Slots[slot] - 1];
            if (cell.m_X == x && cell.m_Y == y && cell.m_Z == z)
            {
                break;
            }

            slot = (slot + 1) & mask;
        }

        return slot;
    }

    static uint32_t AddToCell(School* school, const Row& row, float scale)
    {
        // Floor keeps cells half-open on both sides of the origin.
        int32_t  x    = (int32_t)floorf(row.m_Position.m_Values[0] * scale);
        int32_t  y    = (int32_t)floorf(row.m_Position.m_Values[1] * scale);
        int32_t  z    = (int32_t)floorf(row.m_Position.m_Values[2] * scale);
        uint32_t slot = FindSlot(school, x, y, z);
        if (!school->m_Slots[slot])
        {
            Cell cell =
            {
                .m_X = x,
                .m_Y = y,
                .m_Z = z
            };

            school->m_Cells.Push(cell);
            school->m_Slots[slot] = school->m_Cells.Size();
        }

        uint32_t cell_index = school->m_Slots[slot] - 1;
        Cell*    cell       = &school->m_Cells[cell_index];

        ++cell->m_Count;
        cell->m_PositionSum = Add(cell->m_PositionSum, row.m_Position);
        cell->m_HeadingSum  = Add(cell->m_HeadingSum, row.m_Heading);

        return cell_index;
    }

    static void AddNeighbor(Cell* cell, const Cell& neighbor)
    {
        cell->m_NeighborhoodSum    = Add(cell->m_NeighborhoodSum, neighbor.m_PositionSum);
        cell->m_NeighborhoodCount += neighbor.m_Count;
    }

    static void AccumulateNeighborhood(School* school, Cell* cell)
    {
        // One job owns this school. Visit each touching pair once and update both cells.
        static const int32_t offsets[][3] =
        {
            {  1,  0, 0 },
            { -1,  1, 0 },
            {  0,  1, 0 },
            {  1,  1, 0 },
            { -1, -1, 1 },
            {  0, -1, 1 },
            {  1, -1, 1 },
            { -1,  0, 1 },
            {  0,  0, 1 },
            {  1,  0, 1 },
            { -1,  1, 1 },
            {  0,  1, 1 },
            {  1,  1, 1 }
        };

        AddNeighbor(cell, *cell);
        for (uint32_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i)
        {
            uint32_t slot = FindSlot(school,
                                     cell->m_X + offsets[i][0],
                                     cell->m_Y + offsets[i][1],
                                     cell->m_Z + offsets[i][2]);
            uint32_t index = school->m_Slots[slot];
            if (index)
            {
                Cell* neighbor = &school->m_Cells[index - 1];
                AddNeighbor(cell, *neighbor);
                AddNeighbor(neighbor, *cell);
            }
        }
    }

    // Strides are 1, 4 and 16 modulo 64, so all 27 offsets in a 3x3x3
    // neighborhood have distinct hashes even in the smallest table.
    // Distant cells that hash to these buckets fail the distance test.
    static const uint32_t STRIDE_Y = 260;
    static const uint32_t STRIDE_Z = 11024;

    static uint32_t Bucket(const DataStoreVector3& position, float scale)
    {
        uint32_t x = (int32_t)floorf(position.m_Values[0] * scale);
        uint32_t y = (int32_t)floorf(position.m_Values[1] * scale);
        uint32_t z = (int32_t)floorf(position.m_Values[2] * scale);
        return x + y * STRIDE_Y + z * STRIDE_Z;
    }

    // Counting sort places the position snapshot in contiguous bucket ranges.
    static void SortNeighbors(School* school, HDataStoreQuery query, float scale)
    {
        uint32_t* offsets  = school->m_Offsets.Begin();
        uint32_t  capacity = school->m_Offsets.Size() - 1;
        uint32_t  total    = 0;
        for (uint32_t i = 0; i < capacity; ++i)
        {
            total += offsets[i];
            offsets[i] = total;
        }

        offsets[capacity] = total;

        uint32_t          index = 0;
        DataStoreIterator it    = DataStoreQueryIter(query);

        while (DataStoreIterNext(&it))
        {
            uint32_t   count;
            const Row* rows = (const Row*)DataStoreIterGetDataMutable(&it, &count);

            for (uint32_t i = 0; i < count; ++i)
            {
                uint32_t slot = Bucket(rows[i].m_Position, scale) & (capacity - 1);
                school->m_Neighbors[--offsets[slot]] = Neighbor { rows[i].m_Position, index++ };
            }
        }
    }

    static DataStoreVector3 Repel(const School& school, const DataStoreVector3& position, uint32_t index,
                                  uint32_t begin, uint32_t end, float inverse,
                                  DataStoreVector3 force)
    {
        const float     radius    = school.m_Settings.m_SeparationRadius;
        const Neighbor* neighbors = school.m_Neighbors.Begin();
        for (uint32_t i = begin; i < end; ++i)
        {
            const Neighbor&  neighbor = neighbors[i];
            DataStoreVector3 delta    = Sub(position, neighbor.m_Position);
            float            d2       = LengthSquared(delta);

            if (d2 > 1e-12f)
            {
                // Unit direction away from this neighbor, weighted by 1 - distance / radius.
                // Select zero outside the radius to avoid an unpredictable branch per candidate.
                float weight = 1.0f / sqrtf(d2) - inverse;
                force = Add(force, Mul(delta, d2 < radius * radius ? weight : 0.0f));
            }
            else if (index != neighbor.m_Index)
            {
                // Coincident fish need opposite, repeatable escape directions.
                DataStoreVector3 escape = Vector(0, 0, 0);
                escape.m_Values[Mix(index ^ neighbor.m_Index) % 3] = index < neighbor.m_Index ? 1.0f : -1.0f;
                force = Add(force, escape);
            }
        }

        return force;
    }

    static DataStoreVector3 Separation(const School& school, const DataStoreVector3& position, uint32_t index)
    {
        float            radius = school.m_Settings.m_SeparationRadius;
        DataStoreVector3 force  = Vector(0, 0, 0);

        if (radius <= 0 || school.m_Settings.m_Separation == 0)
        {
            return force;
        }

        // A bucket is one radius wide. Scan three adjacent X buckets as one range.
        const float     inverse  = 1.0f / radius;
        const uint32_t  first    = Bucket(position, inverse) - STRIDE_Y - STRIDE_Z - 1;
        const uint32_t  capacity = school.m_Offsets.Size() - 1;
        const uint32_t* offsets  = school.m_Offsets.Begin();
        for (uint32_t z = 0; z < 3; ++z)
        {
            for (uint32_t y = 0; y < 3; ++y)
            {
                uint32_t slot = (first + y * STRIDE_Y + z * STRIDE_Z) & (capacity - 1);
                uint32_t end  = slot + 3;
                if (end > capacity)
                {
                    force = Repel(school, position, index, offsets[slot], offsets[capacity], inverse, force);
                    slot = 0;
                    end -= capacity;
                }

                force = Repel(school, position, index, offsets[slot], offsets[end], inverse, force);
            }
        }

        return Mul(force, school.m_Settings.m_Separation);
    }

    static void BuildSchoolCells(HDataStoreQuery query, uint32_t first, uint32_t num_rows, void* context)
    {
        School* school = (School*)context;
        World*  world  = school->m_World;
        school->m_Cells.SetSize(0);

        if (!num_rows)
        {
            return;
        }

        memset(school->m_Slots.Begin(), 0, school->m_Slots.Size() * sizeof(uint32_t));

        const float radius         = school->m_Settings.m_SeparationRadius;
        const float neighbor_scale = radius > 0 && school->m_Settings.m_Separation > 0 ? 1.0f / radius : 0;

        if (neighbor_scale > 0)
        {
            memset(school->m_Offsets.Begin(), 0, school->m_Offsets.Size() * sizeof(uint32_t));
        }

        float             scale = 1.0f / school->m_Settings.m_CellSize;
        DataStoreIterator it    = DataStoreQueryIterRange(query, first, num_rows);
        uint32_t          index = first;

        while (DataStoreIterNext(&it))
        {
            uint32_t   count;
            const Row* rows = (const Row*)DataStoreIterGetDataMutable(&it, &count);

            for (uint32_t i = 0; i < count; ++i)
            {
                if (neighbor_scale > 0)
                {
                    uint32_t slot = Bucket(rows[i].m_Position, neighbor_scale) & (school->m_Offsets.Size() - 2);
                    ++school->m_Offsets[slot];
                }

                school->m_RowCells[index++] = AddToCell(school, rows[i], scale);
            }
        }

        if (neighbor_scale > 0)
        {
            SortNeighbors(school, query, neighbor_scale);
        }

        for (uint32_t i = 0; i < school->m_Cells.Size(); ++i)
        {
            Cell*            cell   = &school->m_Cells[i];
            DataStoreVector3 center = Mul(cell->m_PositionSum, 1.0f / cell->m_Count);

            cell->m_Target = LengthSquared(Sub(world->m_Targets[0], center)) <=
                             LengthSquared(Sub(world->m_Targets[1], center)) ? 0 : 1;

            cell->m_ObstacleDistance = sqrtf(LengthSquared(Sub(world->m_Obstacle, center)));

            if (world->m_Cohesion && school->m_Settings.m_Cohesion > 0)
            {
                AccumulateNeighborhood(school, cell);
            }
        }
    }

    static bool AvoidingShark(const Cell& cell, const Settings& settings)
    {
        return cell.m_ObstacleDistance < settings.m_AvoidRadius;
    }

    static Row Steer(const Row& row, const Cell& cell, const Settings& settings,
                     const DataStoreVector3* targets, const DataStoreVector3& obstacle,
                     float dt, const DataStoreVector3& separation)
    {
        // A unit correction for even a tiny mismatch locks nearby fish in formation.
        const float full_alignment_error = 0.5f;

        DataStoreVector3 mean_heading = Mul(cell.m_HeadingSum, 1.0f / cell.m_Count);
        DataStoreVector3 alignment    = Mul(SteeringDirection(Sub(mean_heading, row.m_Heading), full_alignment_error),
                                            settings.m_Alignment);
        DataStoreVector3 attraction   = Mul(Normalize(Sub(targets[cell.m_Target], row.m_Position), Vector(0, 0, 0)),
                                            settings.m_Attraction);

        DataStoreVector3 steering = Add(alignment, attraction);
        DataStoreVector3 regroup  = Vector(0, 0, 0);

        if (cell.m_NeighborhoodCount > 1)
        {
            // Pull toward the other fish's mean position, with unit strength at one cell width.
            float            count    = (float)cell.m_NeighborhoodCount;
            DataStoreVector3 delta    = Sub(cell.m_NeighborhoodSum, Mul(row.m_Position, count));
            DataStoreVector3 cohesion = Mul(delta, settings.m_Cohesion / ((count - 1.0f) * settings.m_CellSize));

            steering = Add(steering, cohesion);

            // Fish on the edge need a tighter turn before the school leaves their neighborhood.
            // Only fish in adjacent cells contribute to the extra weight. A full cell needs no help.
            const float volume_per_fish = 16.0f;
            const float max_turn        = 8.0f;
            const float size            = settings.m_CellSize;
            const float full_cell       = size * size * size / volume_per_fish;

            if (cell.m_Count < full_cell)
            {
                float weight = (fminf(count, full_cell) - cell.m_Count) / full_cell;
                regroup = Mul(SteeringDirection(cohesion, 1.0f), max_turn * weight);
            }
        }

        // Keep small turns small. With only separation active, start from the current heading.
        DataStoreVector3 desired = LengthSquared(steering) > 1e-12f ? SteeringDirection(steering, 1.0f) : row.m_Heading;

        // Apply the extra turn after limiting the combined steering. Speed stays constant.
        desired = Add(desired, regroup);
        desired = Add(desired, separation);

        if (AvoidingShark(cell, settings))
        {
            DataStoreVector3 away          = Normalize(Sub(row.m_Position, obstacle), row.m_Heading);
            DataStoreVector3 safe_position = Add(obstacle, Mul(away, settings.m_AvoidRadius));

            // Preserve the displacement so a deeper incursion produces a sharper turn.
            desired = Sub(safe_position, row.m_Position);
        }

        const float turn_height = 12.0f;
        float       clearance   = row.m_Position.m_Values[1] - MIN_FISH_Y;

        if (clearance < turn_height)
        {
            float lift = turn_height - clearance;
            desired.m_Values[1] = fmaxf(desired.m_Values[1], lift * lift / turn_height);
        }

        DataStoreVector3 heading = Normalize(Add(row.m_Heading, Mul(Sub(desired, row.m_Heading), dt)), row.m_Heading);

        // Even a vertical dive must level out. Preserve speed by redirecting the excess
        // downward motion along the reef, with +Z for a heading that has no horizontal part.
        if (dt > 0 && heading.m_Values[1] * turn_height < -clearance)
        {
            float down = fmaxf(0, clearance / turn_height);
            heading.m_Values[1] = 0;
            heading = Mul(Normalize(heading, Vector(0, 0, 1)), sqrtf(1.0f - down * down));
            heading.m_Values[1] = -down;
        }

        DataStoreVector3 position = Add(row.m_Position, Mul(heading, settings.m_Speed * dt));
        position.m_Values[1] = fmaxf(position.m_Values[1], MIN_FISH_Y);

        return Row { .m_Position = position, .m_Heading = heading };
    }

    static void SteerSchool(HDataStoreQuery query, uint32_t first, uint32_t num_rows, void* context)
    {
        School*           school = (School*)context;
        const World*      world  = school->m_World;
        DataStoreIterator it     = DataStoreQueryIterRange(query, first, num_rows);
        uint32_t          index  = first;

        while (DataStoreIterNext(&it))
        {
            // Read neighbor positions from before the step, even across job boundaries.
            uint32_t count;
            Row*     rows = (Row*)DataStoreIterGetDataMutable(&it, &count);

            for (uint32_t i = 0; i < count; ++i)
            {
                const Cell& cell = school->m_Cells[school->m_RowCells[index]];

                // Shark avoidance overrides the entire steering vector for this cell.
                DataStoreVector3 separation = Vector(0, 0, 0);
                if (!AvoidingShark(cell, school->m_Settings))
                {
                    separation = Separation(*school, rows[i].m_Position, index);
                }

                rows[i] = Steer(rows[i], cell, school->m_Settings,
                                world->m_Targets, world->m_Obstacle, world->m_Dt, separation);
                ++index;
            }
        }
    }

    bool Step(World* world, float dt, bool threaded)
    {
        world->m_Dt    = fmaxf(0.0f, fminf(dt, 0.05f));
        world->m_Time += world->m_Dt;
        AnimateActors(world, world->m_Time);

        if (DataStoreSchedulerBegin(world->m_Store, threaded ? world->m_Jobs : world->m_SerialJobs) != DATASTORE_RESULT_OK)
        {
            return false;
        }

        DataStoreResult event = DataStoreSchedulerEvent(world->m_Store, UPDATE_EVENT);

        // Join ready jobs, leaving unrelated events unsignaled.
        DataStoreResult sync = DataStoreSchedulerSync(world->m_Store);
        DataStoreResult end  = DataStoreSchedulerEnd(world->m_Store);

        return event == DATASTORE_RESULT_OK &&
               sync  == DATASTORE_RESULT_OK &&
               end   == DATASTORE_RESULT_OK;
    }

} // namespace Boids
