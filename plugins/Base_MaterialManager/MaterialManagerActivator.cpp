#include "MaterialManagerActivator.h"
#include "MaterialManager.h"

void MaterialManagerActivator::start()
{
    if (!m_manager)
        m_manager = new MaterialManager;
}

void MaterialManagerActivator::stop()
{
    delete m_manager;
    m_manager = nullptr;
}
