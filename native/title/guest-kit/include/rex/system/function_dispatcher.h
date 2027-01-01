#pragma once
#include <rex/ppc/func.h>
namespace rex::runtime {
class IModuleRegistrar {
 public:
  virtual bool SetFunction(uint32_t guest_address, ::PPCFunc* func) = 0;

 protected:
  ~IModuleRegistrar() = default;
};
}  // namespace rex::runtime
