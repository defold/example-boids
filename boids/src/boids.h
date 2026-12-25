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

#ifndef BOIDS_H
#define BOIDS_H

#include <dmsdk/datastore/datastore.h>
#include <dmsdk/dlib/array.h>
#include <dmsdk/dlib/jobsystem.h>

namespace Boids
{
    struct Row
    {
        DataStoreVector3 m_Position;
        DataStoreVector3 m_Heading;
    };

    struct Settings
    {
        float m_CellSize;         // Edge length of a cubic neighborhood within this school.
        float m_Alignment;
        float m_Separation;
        float m_SeparationRadius; // World units, independent of the alignment grid.
        float m_Cohesion;
        float m_Attraction;
        float m_Speed;
        float m_AvoidRadius;
    };

    struct Cell
    {
        int32_t          m_X, m_Y, m_Z;       // Full coordinates disambiguate hash collisions.
        uint32_t         m_Count;
        DataStoreVector3 m_PositionSum;
        DataStoreVector3 m_HeadingSum;
        uint32_t         m_Target;
        float            m_ObstacleDistance;
        DataStoreVector3 m_NeighborhoodSum;
        uint32_t         m_NeighborhoodCount; // Includes this cell. Zero when cohesion is off.
    };

    struct World;

    struct Neighbor
    {
        DataStoreVector3 m_Position;
        uint32_t         m_Index;
    };

    struct School
    {
        World*               m_World;
        dmhash_t             m_Type;
        HDataStoreQuery      m_Query;
        Settings             m_Settings;  // Shared by every row in this school.

        dmArray<DataStoreId> m_Ids;
        dmArray<uint32_t>    m_RowCells;
        dmArray<uint32_t>    m_Slots;     // Cell index + 1; zero denotes an empty hash slot.
        dmArray<Cell>        m_Cells;

        dmArray<Neighbor>    m_Neighbors; // Read-only position snapshot for the steering jobs.
        dmArray<uint32_t>    m_Offsets;   // Consecutive bucket ranges in m_Neighbors.
    };

    struct World
    {
        HDataStoreContext m_Store;     // Borrowed; the caller owns the store.
        DataStoreId       m_Group;     // Caller-provided owner ID for this world's rows.
        uint64_t          m_Tables[4]; // Successfully registered school and actor tables.
        uint32_t          m_TableCount;

        HJobContext       m_Jobs;       // Application-owned; all callbacks drained before teardown.
        HJobContext       m_SerialJobs; // Zero-worker context exercises the same scheduled callback.
        uint32_t          m_FunctionCount;
        bool              m_EventRegistered;

        School            m_Schools[2];
        DataStoreVector3  m_Targets[2];
        DataStoreVector3  m_Obstacle;
        DataStoreVector3  m_ActorHeadings[3]; // Gold target, silver target, shark.

        dmArray<Row>      m_SpawnRows; // New rows for the most recent population increase.
        uint32_t          m_Seed;
        float             m_Dt;
        float             m_Time;
        bool              m_Cohesion;
    };

    // Call Create/Destroy between schedules, with no active query reservations.
    World*           Create(HDataStoreContext store, DataStoreId group, uint32_t seed, uint8_t workers);
    void             Destroy(World* world);

    bool             SetPopulation(World* world, uint32_t school, uint32_t count);
    bool             Step(World* world, float dt, bool threaded);
    void             AnimateActors(World* world, float time);

    DataStoreVector3 Vector(float x, float y, float z);
} // namespace Boids

#endif
