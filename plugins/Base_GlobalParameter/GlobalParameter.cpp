#include "GlobalParameter.h"

#include <PublicVariables.h>
#include <ServiceRegistry.h>
#include <services/ProjectManagerService.h>

#include "GlobalParameterSettingWidget.h"
#include "ProjectParameterLibrary.h"
#include <QPointer>

GlobalParameter::GlobalParameter()
{
    ServiceRegistry::instance().registerService<GlobalParameterService>(this);
}

BasePage* GlobalParameter::newGlobalParameterSettingWidget()
{
    static QPointer<ProjectParameterLibrary> page;if(!page)page=new ProjectParameterLibrary;page->beforeLoad();return page;
}

void GlobalParameter::newProject()
{
    newGlobalParameterSettingWidget();
}
