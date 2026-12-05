#pragma once
#include "runtime/physics.h"
#include <Jolt/Jolt.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSystem.h>

namespace dfv::runtime {
class PhysicsWorld {
  struct Broad final:JPH::BroadPhaseLayerInterface {
    JPH::uint GetNumBroadPhaseLayers() const override{return 2;}
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer l) const override{return JPH::BroadPhaseLayer(JPH::uint8(l));}
  } broad_;
  struct Pairs final:JPH::ObjectLayerPairFilter {
    bool ShouldCollide(JPH::ObjectLayer a,JPH::ObjectLayer b) const override{return a||b;}
  } pairs_;
  struct Filter final:JPH::ObjectVsBroadPhaseLayerFilter {
    bool ShouldCollide(JPH::ObjectLayer a,JPH::BroadPhaseLayer b) const override{return a||b==JPH::BroadPhaseLayer(1);}
  } filter_;
public:
  JPH::TempAllocatorImplWithMallocFallback temp{64*1024*1024};
  JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
  JPH::PhysicsSystem system;
  explicit PhysicsWorld(const PhysicsOptions &options);
  void add_static_mesh(const ir::Mesh &mesh,const ir::Transform &transform,const std::function<bool()> &cancel={});
};
}
