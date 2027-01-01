// Venom guest kit: std::recursive_mutex as the Microsoft C++ runtime library exports it.
#pragma once
extern "C" {
struct _Mtx_internal_imp_t;
int __cdecl _Mtx_lock(_Mtx_internal_imp_t*);
int __cdecl _Mtx_unlock(_Mtx_internal_imp_t*);
}
namespace std {
[[noreturn]] void __cdecl _Throw_Cpp_error(int);
class recursive_mutex {
 public:
  void lock() {
    if (_Mtx_lock(reinterpret_cast<_Mtx_internal_imp_t*>(this)) != 0) _Throw_Cpp_error(5);
  }
  void unlock() noexcept { (void)_Mtx_unlock(reinterpret_cast<_Mtx_internal_imp_t*>(this)); }
};
}  // namespace std
namespace rex::thread {
class global_critical_region {
 public:
  static std::recursive_mutex& mutex();
  struct Held {
    std::recursive_mutex& m;
    Held() : m(mutex()) { m.lock(); }
    ~Held() { m.unlock(); }
    Held(const Held&) = delete;
  };
  static Held AcquireDirect() { return Held(); }
};
}  // namespace rex::thread
