#include "SolverActivator.h"
#include "Solver.h"

void SolverActivator::start()
{
    if (!m_solver)
        m_solver = new Solver;
}

void SolverActivator::stop()
{
    delete m_solver;
    m_solver = nullptr;
}
