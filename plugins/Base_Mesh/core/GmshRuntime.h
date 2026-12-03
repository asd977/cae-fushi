#pragma once

#include <gmsh.h>
#include <QRecursiveMutex>

// Gmsh uses process-global state. All access from Base_Mesh must pass through
// this gate so that mesh generation, quality checks, import and clear cannot
// mutate the global model concurrently.
class GmshRuntime final
{
public:
    class Exclusive
    {
    public:
        // wait=false is intended for worker/UI entry points: fail fast instead
        // of queueing a second operation that could overwrite the first result.
        explicit Exclusive(bool wait = false)
        {
            if (wait)
            {
                mutex().lock();
                m_locked = true;
            }
            else
            {
                m_locked = mutex().tryLock(0);
            }

            if (m_locked)
            {
                try
                {
                    ensureInitializedLocked();
                }
                catch (...)
                {
                    mutex().unlock();
                    m_locked = false;
                    throw;
                }
            }
        }

        ~Exclusive()
        {
            if (m_locked)
                mutex().unlock();
        }

        Exclusive(const Exclusive&) = delete;
        Exclusive& operator=(const Exclusive&) = delete;

        bool acquired() const { return m_locked; }

        void release()
        {
            if (!m_locked) return;
            mutex().unlock();
            m_locked = false;
        }

    private:
        bool m_locked = false;
    };

    static bool isBusy()
    {
        if (mutex().tryLock(0))
        {
            mutex().unlock();
            return false;
        }
        return true;
    }

    // Must only be called while holding Exclusive.
    static void resetModel()
    {
        ensureInitializedLocked();
        gmsh::clear();
    }

private:
    static QRecursiveMutex& mutex()
    {
        static QRecursiveMutex s_mutex;
        return s_mutex;
    }

    static void ensureInitializedLocked()
    {
        if (gmsh::isInitialized())
            return;
        int argc = 0;
        char** argv = nullptr;
        gmsh::initialize(argc, argv);
    }
};
