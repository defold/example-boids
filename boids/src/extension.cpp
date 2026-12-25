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
#include "rotation.h"

#include <dmsdk/sdk.h>
#include <dmsdk/dlib/context_registry.h>
#include <dmsdk/dlib/hashtable.h>
#include <dmsdk/dlib/time.h>
#include <dmsdk/gameobject/gameobject.h>
#include <dmsdk/resource/resource.h>

namespace
{
    struct Scene
    {
        Boids::World*                            m_World;
        dmGameObject::HCollection                m_Collection;
        dmGameObject::HPrototype                 m_Prototypes[3];
        dmHashTable64<dmGameObject::HGameObject> m_Objects;
        dmGameObject::HGameObject                m_Actors[3];
        float                                    m_FishSize;
        bool                                     m_Threaded;
        bool                                     m_Paused;
        bool                                     m_UpdateFailed;
        double                                   m_SimulationMs;
        double                                   m_TransformMs;
    };

    static HResourceFactory  g_Factory;
    static HDataStoreContext g_DataStore;
    static Scene*            g_Scene;

    static const char* g_Prototypes[] =
    {
        "/assets/gold_fish.goc",
        "/assets/silver_fish.goc",
        "/assets/shark.goc"
    };

    static const uint32_t MAX_SCHOOL      = 50000;
    static const float    BASE_FISH_SCALE = 0.32f;

    static dmVMath::Point3 Position(const DataStoreVector3& p)
    {
        return dmVMath::Point3(p.m_Values[0], p.m_Values[1], p.m_Values[2]);
    }

    static dmGameObject::HGameObject Spawn(Scene* scene, uint32_t model,
                                           const DataStoreVector3& p,
                                           const DataStoreVector3& heading, float scale)
    {
        return dmGameObject::Spawn(scene->m_Collection, scene->m_Prototypes[model], g_Prototypes[model],
                                   dmGameObject::CreateInstanceId(), 0,
                                   Position(p), Boids::Rotation(heading), dmVMath::Vector3(scale));
    }

    static bool Population(Scene* scene, uint32_t count)
    {
        for (uint32_t s = 0; s < 2; ++s)
        {
            Boids::School* school   = &scene->m_World->m_Schools[s];
            uint32_t       previous = school->m_Ids.Size();

            for (uint32_t i = count; i < previous; ++i)
            {
                DataStoreId id = school->m_Ids[i];
                dmGameObject::Delete(scene->m_Collection, *scene->m_Objects.Get(id), false);
                scene->m_Objects.Erase(id);
            }

            if (!Boids::SetPopulation(scene->m_World, s, count))
            {
                return false;
            }

            for (uint32_t i = previous; i < count; ++i)
            {
                const Boids::Row&         row    = scene->m_World->m_SpawnRows[i - previous];
                dmGameObject::HGameObject object = Spawn(scene, s, row.m_Position, row.m_Heading,
                                                         BASE_FISH_SCALE * scene->m_FishSize);

                if (!object)
                {
                    // Keep both the table and the handle map consistent on a partial spawn.
                    Boids::SetPopulation(scene->m_World, s, i);
                    return false;
                }

                scene->m_Objects.Put(school->m_Ids[i], object);
            }
        }

        return true;
    }

    static bool Transform(Scene* scene)
    {
        for (uint32_t s = 0; s < 2; ++s)
        {
            Boids::School* school = &scene->m_World->m_Schools[s];
            if (DataStoreQueryTryBegin(school->m_Query) != DATASTORE_RESULT_OK)
            {
                return false;
            }

            DataStoreIterator it = DataStoreQueryIter(school->m_Query);
            while (DataStoreIterNext(&it))
            {
                DataStoreRowIterator rows = DataStoreIterRows(&it);
                while (DataStoreRowIterNext(&rows))
                {
                    dmGameObject::HGameObject object = *scene->m_Objects.Get(DataStoreRowIterGetId(&rows));
                    const Boids::Row*         row    = (const Boids::Row*)DataStoreRowIterGetData(&rows);

                    dmGameObject::SetPosition(object, Position(row->m_Position));
                    dmGameObject::SetRotation(object, Boids::Rotation(row->m_Heading));
                }
            }

            DataStoreQueryEnd(school->m_Query);
        }

        return true;
    }

    static void TransformActors(Scene* scene)
    {
        Boids::World* world = scene->m_World;
        for (uint32_t i = 0; i < 3; ++i)
        {
            dmGameObject::SetPosition(scene->m_Actors[i],
                                      Position(i == 2 ? world->m_Obstacle : world->m_Targets[i]));
            dmGameObject::SetRotation(scene->m_Actors[i], Boids::Rotation(world->m_ActorHeadings[i]));
        }
    }

    static void Stop(bool delete_objects)
    {
        if (!g_Scene)
        {
            return;
        }

        // The extension update joins its jobs before game-object callbacks can call stop().
        if (delete_objects)
        {
            Population(g_Scene, 0);
            for (uint32_t i = 0; i < 3; ++i)
            {
                if (g_Scene->m_Actors[i])
                {
                    dmGameObject::Delete(g_Scene->m_Collection, g_Scene->m_Actors[i], false);
                }
            }
        }

        Boids::Destroy(g_Scene->m_World);
        for (uint32_t i = 0; i < 3; ++i)
        {
            if (g_Scene->m_Prototypes[i])
            {
                ResourceRelease(g_Factory, g_Scene->m_Prototypes[i]);
            }
        }

        delete g_Scene;
        g_Scene = 0;
    }

    static int Start(lua_State* L)
    {
        uint32_t count   = (uint32_t)luaL_checkint(L, 1);
        int      workers = luaL_optint(L, 2, 4);

        if (count > MAX_SCHOOL || workers < 0 || workers > 16)
        {
            return luaL_error(L, "Expected 0..50000 fish per school and 0..16 workers");
        }

        if (g_Scene)
        {
            return luaL_error(L, "The boids scene has already started");
        }

        dmGameObject::HGameObject owner = dmScript::CheckGOInstance(L);
        Scene*                    scene = new Scene();

        scene->m_Collection = dmGameObject::GetCollection(owner);
        scene->m_World      = Boids::Create(g_DataStore, owner, 2026, (uint8_t)workers);

        if (!scene->m_World)
        {
            delete scene;
            return luaL_error(L, "Could not initialize the boids tables");
        }

        scene->m_Threaded = workers > 0;
        scene->m_FishSize = 2.5f;
        scene->m_Objects.SetCapacity(MAX_SCHOOL * 2);

        g_Scene = scene;

        for (uint32_t i = 0; i < 3; ++i)
        {
            if (ResourceGet(g_Factory, g_Prototypes[i], (void**)&scene->m_Prototypes[i]) != RESOURCE_RESULT_OK)
            {
                Stop(true);
                return luaL_error(L, "Could not load a boids prototype");
            }
        }

        for (uint32_t i = 0; i < 3; ++i)
        {
            scene->m_Actors[i] = Spawn(scene, i,
                                       i == 2 ? scene->m_World->m_Obstacle : scene->m_World->m_Targets[i],
                                       Boids::Vector(0, 0, 1),
                                       i == 2 ? 4.0f : 2.2f);

            if (!scene->m_Actors[i])
            {
                Stop(true);
                return luaL_error(L, "Could not spawn a target or shark");
            }
        }

        if (!Population(scene, count))
        {
            Stop(true);
            return luaL_error(L, "Could not create all fish; check collection/model capacity");
        }

        TransformActors(scene);
        return 0;
    }

    static dmExtension::Result UpdateExtension(dmExtension::Params* params)
    {
        if (!g_Scene)
        {
            return dmExtension::RESULT_OK;
        }

        // Extension updates precede the engine's game-object schedule. Keep this
        // invocation separate so the example can use its own worker context.
        if (g_Scene->m_Paused)
        {
            g_Scene->m_SimulationMs = 0;
            g_Scene->m_TransformMs  = 0;
            return dmExtension::RESULT_OK;
        }

        float dt = 0.0f;
        dmExtension::ParamsGetFloat(params, dmExtension::PARAM_DT, &dt);

        uint64_t start = dmTime::GetMonotonicTime();
        g_Scene->m_UpdateFailed = !Boids::Step(g_Scene->m_World, dt, g_Scene->m_Threaded);

        uint64_t transforms = dmTime::GetMonotonicTime();

        if (!g_Scene->m_UpdateFailed)
        {
            g_Scene->m_UpdateFailed = !Transform(g_Scene);
            TransformActors(g_Scene);
        }

        uint64_t end = dmTime::GetMonotonicTime();

        g_Scene->m_SimulationMs = (transforms - start) / 1000.0;
        g_Scene->m_TransformMs  = (end - transforms) / 1000.0;
        return dmExtension::RESULT_OK;
    }

    static int GetStats(lua_State* L)
    {
        if (!g_Scene)
        {
            return luaL_error(L, "Start the boids scene before updating");
        }

        if (g_Scene->m_UpdateFailed)
        {
            return luaL_error(L, "Could not complete the scheduled boids update");
        }

        lua_pushnumber(L, g_Scene->m_SimulationMs);
        lua_pushnumber(L, g_Scene->m_TransformMs);
        lua_pushnumber(L, g_Scene->m_World->m_Time);
        lua_pushinteger(L, g_Scene->m_Objects.Size());
        lua_pushinteger(L, JobSystemGetWorkerCount(g_Scene->m_World->m_Jobs));

        return 5;
    }

    static int GetSettings(lua_State* L)
    {
        if (!g_Scene)
        {
            return luaL_error(L, "Start the scene before reading settings");
        }

        const Boids::School*   schools  = g_Scene->m_World->m_Schools;
        const Boids::Settings& settings = schools[0].m_Settings;

        lua_newtable(L);

        lua_pushnumber(L, g_Scene->m_FishSize);
        lua_setfield(L, -2, "fish_size");
        lua_pushnumber(L, settings.m_CellSize);
        lua_setfield(L, -2, "cell_size");
        lua_pushnumber(L, settings.m_Speed);
        lua_setfield(L, -2, "speed");

        lua_pushnumber(L, settings.m_Alignment);
        lua_setfield(L, -2, "alignment");
        lua_pushnumber(L, settings.m_Separation);
        lua_setfield(L, -2, "separation");
        lua_pushnumber(L, settings.m_SeparationRadius);
        lua_setfield(L, -2, "separation_radius");
        lua_pushnumber(L, settings.m_Cohesion);
        lua_setfield(L, -2, "cohesion");
        lua_pushnumber(L, settings.m_Attraction);
        lua_setfield(L, -2, "attraction");

        lua_pushnumber(L, settings.m_AvoidRadius);
        lua_setfield(L, -2, "gold_radius");
        lua_pushnumber(L, schools[1].m_Settings.m_AvoidRadius);
        lua_setfield(L, -2, "silver_radius");

        return 1;
    }

    static float ReadSetting(lua_State* L, const char* name, float min_value, float max_value)
    {
        lua_getfield(L, 1, name);
        float value = luaL_checknumber(L, -1);
        lua_pop(L, 1);

        if (!(value >= min_value && value <= max_value))
        {
            luaL_error(L, "Invalid boids setting '%s'", name);
        }

        return value;
    }

    static int SetSettings(lua_State* L)
    {
        if (!g_Scene)
        {
            return luaL_error(L, "Start the scene before changing settings");
        }

        luaL_checktype(L, 1, LUA_TTABLE);

        Boids::Settings settings =
        {
            .m_CellSize         = ReadSetting(L, "cell_size",            2,   20),
            .m_Alignment        = ReadSetting(L, "alignment",            0,    4),
            .m_Separation       = ReadSetting(L, "separation",           0,    4),
            .m_SeparationRadius = ReadSetting(L, "separation_radius", 0.1f, 2.5f),
            .m_Cohesion         = ReadSetting(L, "cohesion",             0,    4),
            .m_Attraction       = ReadSetting(L, "attraction",           0,    4),
            .m_Speed            = ReadSetting(L, "speed",                0,   50),
            .m_AvoidRadius      = ReadSetting(L, "gold_radius",          0,   60)
        };

        float silver_radius = ReadSetting(L, "silver_radius",    0,   60);
        float fish_size     = ReadSetting(L, "fish_size",     0.5f, 4.0f);

        Boids::School* schools = g_Scene->m_World->m_Schools;
        schools[0].m_Settings  = settings;
        settings.m_AvoidRadius = silver_radius;
        schools[1].m_Settings  = settings;

        // Only the schooling fish are in m_Objects. Resizing also works while paused.
        if (fish_size != g_Scene->m_FishSize)
        {
            g_Scene->m_FishSize = fish_size;

            dmHashTable64<dmGameObject::HGameObject>::Iterator it = g_Scene->m_Objects.GetIterator();
            while (it.Next())
            {
                dmGameObject::SetScale(it.GetValue(), BASE_FISH_SCALE * fish_size);
            }
        }

        return 0;
    }

    static int SetPopulation(lua_State* L)
    {
        int count = luaL_checkint(L, 1);

        if (!g_Scene || count < 0 || count > (int)MAX_SCHOOL)
        {
            return luaL_error(L, "Expected a running scene and 0..50000 fish per school");
        }

        if (!Population(g_Scene, (uint32_t)count))
        {
            return luaL_error(L, "Could not change the fish population");
        }

        return 0;
    }

    static int SetPaused(lua_State* L)
    {
        if (!g_Scene)
        {
            return luaL_error(L, "Start the scene before pausing");
        }

        g_Scene->m_Paused = lua_toboolean(L, 1);
        return 0;
    }

    static int SetThreaded(lua_State* L)
    {
        if (!g_Scene)
        {
            return luaL_error(L, "Start the scene before changing its mode");
        }

        g_Scene->m_Threaded = lua_toboolean(L, 1);
        return 0;
    }

    static int SetCohesion(lua_State* L)
    {
        if (!g_Scene)
        {
            return luaL_error(L, "Start the scene before changing cohesion");
        }

        g_Scene->m_World->m_Cohesion = lua_toboolean(L, 1);
        return 0;
    }

    static int Reset(lua_State* L)
    {
        if (!g_Scene)
        {
            return luaL_error(L, "Start the scene before resetting it");
        }

        if (!Population(g_Scene, 0))
        {
            return luaL_error(L, "Could not reset the fish population");
        }

        g_Scene->m_World->m_Time = 0;
        Boids::AnimateActors(g_Scene->m_World, 0);
        TransformActors(g_Scene);

        // Lua repopulates next frame, after the engine processes deferred GO deletions.
        return 0;
    }

    static int StopLua(lua_State*)
    {
        Stop(true);
        return 0;
    }

    static const luaL_reg METHODS[] =
    {
        { "start",           Start         },
        { "get_stats",       GetStats      },
        { "get_settings",    GetSettings   },
        { "set_settings",    SetSettings   },
        { "set_paused",      SetPaused     },
        { "set_population",  SetPopulation },
        { "set_threaded",    SetThreaded   },
        { "set_cohesion",    SetCohesion   },
        { "reset",           Reset         },
        { "stop",            StopLua       },
        { 0,                 0             }
    };

    static dmExtension::Result Initialize(dmExtension::Params* params)
    {
        HContextRegistry contexts = dmExtension::ParamsGetContextRegistry(params);

        g_Factory   = (HResourceFactory)ContextRegistryGet(contexts, RESOURCE_FACTORY_CONTEXT_NAME);
        g_DataStore = (HDataStoreContext)ContextRegistryGet(contexts, DATASTORE_CONTEXT_NAME);

        if (!g_DataStore)
        {
            dmLogError("Boids requires an engine with the datastore context");
            return dmExtension::RESULT_INIT_ERROR;
        }

        lua_State* L = (lua_State*)ContextRegistryGet(contexts, LUA_CONTEXT_NAME);
        luaL_register(L, "boids", METHODS);
        lua_pop(L, 1);
        return dmExtension::RESULT_OK;
    }

    static dmExtension::Result Finalize(dmExtension::Params*)
    {
        // The collection owns its remaining objects during engine teardown.
        Stop(false);

        g_Factory   = 0;
        g_DataStore = 0;
        return dmExtension::RESULT_OK;
    }

    static dmExtension::Result RegisterExtension(dmExtension::HExtension extension)
    {
        dmExtension::SetInitializeFn(extension, Initialize);
        dmExtension::SetUpdateFn(extension, UpdateExtension);
        dmExtension::SetFinalizeFn(extension, Finalize);
        return dmExtension::RESULT_OK;
    }

} // namespace

DM_DECLARE_EXTENSION(BoidsExtension, RegisterExtension, 0)
