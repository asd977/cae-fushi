#include "PhysicalFieldActivator.h"
#include "PhysicalField.h"

void PhysicalFieldActivator::start()
{
    if (!m_field)
        m_field = new PhysicalField;
}

void PhysicalFieldActivator::stop()
{
    delete m_field;
    m_field = nullptr;
}
