#ifndef FLUIDSERVICE_H
#define FLUIDSERVICE_H

struct FluidService
{
    virtual ~FluidService() {};
    virtual void newProject() = 0;
};

#endif // FLUIDSERVICE_H
