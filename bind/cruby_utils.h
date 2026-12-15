#pragma once

#include <cctype>
#include <cstddef>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "ruby.h"
#include "ruby/encoding.h"
#include "ruby/intern.h"
#include "ruby/internal/arithmetic/int.h"
#include "ruby/internal/arithmetic/long_long.h"

#undef DrawText
#undef ERROR
// Ruby's Windows remapping of access() collides with Dawn's C++ initializer.
#undef access

#include "core/common/disposable.h"
#include "core/common/exception.h"
#include "core/common/logger.h"
#include "core/common/object.h"
#include "core/common/refptr.h"

// Exported objspace symbol (declared in Ruby's private internal/gc.h, absent
// from the public headers). True for dead objects awaiting sweep; used to reject
// a stale canonical-wrapper cache instead of resurrecting a collected object.
extern "C" int rb_objspace_garbage_object_p(VALUE obj);

namespace binding {

// The native object only caches this weak back-pointer. The Ruby wrapper
// owns the record and one native reference. A retiring wrapper can never
// clear a newer wrapper's cache entry.
struct NativeWrapper {
  urge::Object* object;
  VALUE self;
  // Only references whose lifetime ends at dispose or reinitialization.
  VALUE disposable_attributes = Qnil;
};

inline NativeWrapper* GetNativeWrapper(VALUE self) {
  return static_cast<NativeWrapper*>(RTYPEDDATA_DATA(self));
}

inline void ReleaseDataType(void* ptr) {
  if (!ptr)
    return;
  auto* wrapper = static_cast<NativeWrapper*>(ptr);
  auto* object = wrapper->object;
  if (object->script_tag() == reinterpret_cast<std::uintptr_t>(wrapper))
    object->set_script_tag(0);
  object->Release();
  ruby_xfree(wrapper);
}

void SyncNativeMemoryUsage();

inline void MarkDisposableAttributes(void* ptr) {
  auto* wrapper = static_cast<NativeWrapper*>(ptr);
  if (wrapper && !NIL_P(wrapper->disposable_attributes))
    rb_gc_mark_movable(wrapper->disposable_attributes);
}

inline void CompactDataType(void* ptr) {
  if (auto* wrapper = static_cast<NativeWrapper*>(ptr)) {
    wrapper->self = rb_gc_location(wrapper->self);
    if (!NIL_P(wrapper->disposable_attributes))
      wrapper->disposable_attributes =
          rb_gc_location(wrapper->disposable_attributes);
  }
}

template <typename Ty>
inline size_t DataTypeSize(const void* ptr) {
  if (!ptr)
    return 0;
  auto* wrapper = static_cast<const NativeWrapper*>(ptr);
  size_t size = sizeof(NativeWrapper) + sizeof(Ty);
  if constexpr (requires(const Ty& obj) { obj.OwnedResourceBytes(); })
    size += static_cast<const Ty*>(wrapper->object)->OwnedResourceBytes();
  return size;
}

#define RB_DATATYPE_PARENT(Klass, Parent, Mark)                          \
  const rb_data_type_t k##Klass##DataType = {                             \
      #Klass, {Mark, ReleaseDataType, DataTypeSize<urge::Klass>,          \
               CompactDataType, {}}, Parent, nullptr, 0}
#define RB_DECL_TYPE(Klass) extern const rb_data_type_t k##Klass##DataType;
#define RB_DEF_TYPE(Klass) RB_DATATYPE_PARENT(Klass, nullptr, nullptr)
// Ruby uses the concrete type's mark callback even for inherited attributes.
#define RB_DEF_TYPE_INHERIT(Klass, Parent)                                  \
  RB_DATATYPE_PARENT(Klass, &k##Parent##DataType,                           \
                     (std::is_base_of_v<urge::Disposable, urge::Klass>      \
                          ? MarkDisposableAttributes                        \
                          : nullptr))
#define RB_FUNC(name) static VALUE name(int argc, VALUE* argv, VALUE self)

extern VALUE g_reset_exception;
extern VALUE g_rgss_exception;
void RegisterRGSSExceptionRoots();

using RubyMethod = VALUE (*)(int argc, VALUE* argv, VALUE self);
inline void DefineMethod(VALUE klass, const char* name, RubyMethod func) {
  rb_define_method(klass, name, RUBY_METHOD_FUNC(func), -1);
}
inline void DefineClassMethod(VALUE klass, const char* name, RubyMethod func) {
  rb_define_singleton_method(klass, name, RUBY_METHOD_FUNC(func), -1);
}
inline void DefineModuleFunction(VALUE mod, const char* name, RubyMethod func) {
  rb_define_module_function(mod, name, RUBY_METHOD_FUNC(func), -1);
}

// Preserve the signedness and width of constants, including scoped enums.
// `long` is only 32 bits on Windows; casting through it truncates uint64_t
// masks and makes unsigned values above INT32_MAX negative.
template <typename Ty>
inline VALUE WrapConstant(Ty value) {
  if constexpr (std::is_enum_v<Ty>) {
    return WrapConstant(static_cast<std::underlying_type_t<Ty>>(value));
  } else {
    static_assert(std::is_integral_v<Ty>, "Ruby constants must be integers");
    if constexpr (std::is_signed_v<Ty>)
      return LL2NUM(static_cast<long long>(value));
    else
      return ULL2NUM(static_cast<unsigned long long>(value));
  }
}

int ParseArgs(int argc, VALUE* argv, const char* fmt, ...);

inline void CheckArgc(int ac, int ex) {
  if (ac != ex)
    rb_raise(rb_eArgError, "wrong number of arguments (%d for %d)", ac, ex);
}

template <const rb_data_type_t* DataType>
inline VALUE ClassAllocate(VALUE klass) {
  return rb_data_typed_object_wrap(klass, nullptr, DataType);
}

[[noreturn]] void RaiseMissingInstanceData(VALUE self);

bool IsLegacyDisposable(VALUE self);
void CheckDisposedInstanceData(VALUE self);

template <typename Ty, bool kAllowDisposed = false>
inline Ty* GetSelfData(VALUE self) {
  if constexpr (!std::is_base_of_v<urge::Object, Ty>) {
    // Win32API uses its own typed data and allocator.
    auto* data = static_cast<Ty*>(RTYPEDDATA_DATA(self));
    if (!data)
      RaiseMissingInstanceData(self);
    return data;
  } else {
    auto* wrapper = GetNativeWrapper(self);
    if (!wrapper)
      RaiseMissingInstanceData(self);
    if constexpr (!kAllowDisposed)
      CheckDisposedInstanceData(self);
    return static_cast<Ty*>(wrapper->object);
  }
}

// Both entry points consume one native reference even if Ruby allocation or
// lookup raises. nil in klass requests a lookup of the registered class.
VALUE AttachOwnedObject(VALUE self,
                        urge::Object* object,
                        const rb_data_type_t& type);
VALUE LoadOwnedObject(VALUE klass,
                      urge::Object* object,
                      const rb_data_type_t& type);
VALUE WrapOwnedObject(urge::Object* object, const rb_data_type_t& type);

inline VALUE WrapObject(urge::Object* object, const rb_data_type_t& type) {
  if (object)
    object->AddRef();
  return WrapOwnedObject(object, type);
}

inline void CheckInitializer(VALUE self, const rb_data_type_t& type) {
  rb_check_frozen(self);
  if (!RTYPEDDATA_P(self) || RTYPEDDATA_TYPE(self) != &type)
    rb_raise(rb_eTypeError, "incompatible native initializer for %s",
             type.wrap_struct_name);
}

inline bool WrapperMatches(VALUE value,
                           const urge::Object* object,
                           const rb_data_type_t& type) {
  return !NIL_P(value) && rb_typeddata_is_kind_of(value, &type) &&
         GetNativeWrapper(value) && GetNativeWrapper(value)->object == object;
}

inline void RaiseException(const urge::ExceptionState& exception_state) {
  if (!exception_state.HadException())
    return;
  VALUE klass = rb_eStandardError;
  switch (exception_state.type()) {
    case urge::ExceptionState::kExitError:
      klass = rb_eSystemExit;
      break;
    case urge::ExceptionState::kResetError:
      klass = g_reset_exception;
      break;
    case urge::ExceptionState::kRGSSError:
    case urge::ExceptionState::kGPUError:
      klass = g_rgss_exception;
      break;
    case urge::ExceptionState::kIOError:
      klass = rb_const_get(rb_const_get(rb_cObject, rb_intern("Errno")),
                           rb_intern("ENOENT"));
      break;
    case urge::ExceptionState::kStreamError:
      klass = rb_eIOError;
      break;
    case urge::ExceptionState::kInvalidArgument:
      klass = rb_eArgError;
      break;
    default:
      break;
  }
  const char* message = exception_state.message();
  rb_raise(klass, "%s", message);
}

[[noreturn]] void ArgcError(int argc);

template <typename Ty, bool kNullable = false>
inline Ty* CheckObject(VALUE value, const rb_data_type_t& type) {
  if (!NIL_P(value)) {
    auto* wrapper = static_cast<NativeWrapper*>(rb_check_typeddata(value, &type));
    if (!wrapper)
      RaiseMissingInstanceData(value);
    return static_cast<Ty*>(wrapper->object);
  }
  if constexpr (!kNullable)
    rb_raise(rb_eTypeError, "wrong argument type nil (expected %s)",
             type.wrap_struct_name);
  return nullptr;
}

template <typename Ty>
inline Ty* CheckMaybeObject(VALUE value, const rb_data_type_t& type) {
  return CheckObject<Ty, true>(value, type);
}

// Copy the bytes in the native phase, after all argument coercion is complete.
inline std::string CopyRubyString(VALUE string) {
  std::string result(RSTRING_PTR(string), static_cast<size_t>(RSTRING_LEN(string)));
  RB_GC_GUARD(string);
  return result;
}

VALUE WrapOwnedString(std::string* value, bool binary);

VALUE GetDisposableAttribute(VALUE self, const char* name);
void SetDisposableAttribute(VALUE self, const char* name, VALUE value);
void ClearDisposableAttributes(VALUE self);

template <typename Ty>
struct VectorCodec;

template <typename Ty>
inline VALUE WrapVectorOf(const std::vector<Ty>& values) {
  VALUE array = rb_ary_new2(static_cast<long>(values.size()));
  for (const Ty& value : values)
    rb_ary_push(array, VectorCodec<Ty>::To(value));
  return array;
}

template <typename Ty>
inline VALUE WrapOwnedVector(std::vector<Ty>* value) {
  return rb_ensure(
      [](VALUE raw) -> VALUE {
        return WrapVectorOf(*reinterpret_cast<std::vector<Ty>*>(raw));
      },
      reinterpret_cast<VALUE>(value),
      [](VALUE raw) -> VALUE {
        delete reinterpret_cast<std::vector<Ty>*>(raw);
        return Qnil;
      },
      reinterpret_cast<VALUE>(value));
}

template <typename Ty>
inline void CheckNumericElement(VALUE value) {
  if (RB_FLOAT_TYPE_P(value)) {
    if constexpr (std::is_integral<Ty>::value) {
      const double number = RFLOAT_VALUE(value);
      if (number < static_cast<double>((std::numeric_limits<Ty>::min)()) ||
          number > static_cast<double>((std::numeric_limits<Ty>::max)()))
        rb_raise(rb_eRangeError, "vector element out of range");
    }
    return;
  }
  if (!RB_INTEGER_TYPE_P(value))
    rb_raise(rb_eTypeError, "%s", "expected numeric vector elements");
  // FromUnchecked uses NUM2LL for Integer inputs even for float/double
  // vectors. Raise here, before TakeVectorOf owns any native storage.
  const long long number = NUM2LL(value);
  if constexpr (std::is_integral<Ty>::value) {
    if (number < static_cast<long long>((std::numeric_limits<Ty>::min)()) ||
        number > static_cast<long long>((std::numeric_limits<Ty>::max)()))
      rb_raise(rb_eRangeError, "vector element out of range");
  }
}

#define DEFINE_VECTOR_CODEC(Ty, ToRuby)                                \
  template <>                                                          \
  struct VectorCodec<Ty> {                                             \
    static void Check(VALUE value) { CheckNumericElement<Ty>(value); } \
    static Ty FromUnchecked(VALUE value) {                             \
      if (RB_FLOAT_TYPE_P(value))                                      \
        return static_cast<Ty>(RFLOAT_VALUE(value));                   \
      return static_cast<Ty>(NUM2LL(value));                           \
    }                                                                  \
    static VALUE To(Ty value) { return (ToRuby); }                     \
  }

DEFINE_VECTOR_CODEC(int8_t, INT2NUM(value));
DEFINE_VECTOR_CODEC(int16_t, INT2NUM(value));
DEFINE_VECTOR_CODEC(int32_t, INT2NUM(value));
DEFINE_VECTOR_CODEC(uint8_t, UINT2NUM(value));
DEFINE_VECTOR_CODEC(uint16_t, UINT2NUM(value));
DEFINE_VECTOR_CODEC(uint32_t, UINT2NUM(value));
DEFINE_VECTOR_CODEC(int64_t, LL2NUM(value));
DEFINE_VECTOR_CODEC(uint64_t, ULL2NUM(value));
DEFINE_VECTOR_CODEC(float, rb_float_new(value));
DEFINE_VECTOR_CODEC(double, rb_float_new(value));
template <>
struct VectorCodec<std::string> {
  static void Check(VALUE value) {
    if (!RB_TYPE_P(value, T_STRING))
      rb_raise(rb_eTypeError, "%s", "expected String elements");
  }
  static std::string FromUnchecked(VALUE value) {
    return std::string(RSTRING_PTR(value),
                       static_cast<size_t>(RSTRING_LEN(value)));
  }
  static VALUE To(const std::string& value) {
    return rb_enc_str_new(value.c_str(), static_cast<long>(value.size()),
                          rb_utf8_encoding());
  }
};

template <typename Ty>
inline void CheckVectorOf(VALUE value) {
  if (NIL_P(value))
    return;
  if (!RB_TYPE_P(value, T_ARRAY))
    rb_raise(rb_eTypeError, "%s", "expected Array");
  for (long i = 0; i < RARRAY_LEN(value); ++i)
    VectorCodec<Ty>::Check(rb_ary_entry(value, i));
}

template <>
inline void CheckVectorOf<std::string>(VALUE value) {
  if (NIL_P(value) || RB_TYPE_P(value, T_STRING))
    return;
  if (!RB_TYPE_P(value, T_ARRAY))
    rb_raise(rb_eTypeError, "%s", "expected Array or String");
  for (long i = 0; i < RARRAY_LEN(value); ++i) {
    if (!RB_TYPE_P(rb_ary_entry(value, i), T_STRING))
      rb_raise(rb_eTypeError, "%s", "expected String elements");
  }
}

template <typename Ty>
inline std::vector<Ty> TakeVectorOf(VALUE value) {
  std::vector<Ty> result;
  if (NIL_P(value))
    return result;
  result.reserve(static_cast<std::size_t>(RARRAY_LEN(value)));
  for (long i = 0; i < RARRAY_LEN(value); ++i)
    result.push_back(VectorCodec<Ty>::FromUnchecked(rb_ary_entry(value, i)));
  return result;
}

template <>
inline std::vector<std::string> TakeVectorOf<std::string>(VALUE value) {
  std::vector<std::string> result;
  if (NIL_P(value))
    return result;
  if (RB_TYPE_P(value, T_STRING)) {
    result.push_back(VectorCodec<std::string>::FromUnchecked(value));
    return result;
  }
  result.reserve(static_cast<std::size_t>(RARRAY_LEN(value)));
  for (long i = 0; i < RARRAY_LEN(value); ++i)
    result.push_back(
        VectorCodec<std::string>::FromUnchecked(rb_ary_entry(value, i)));
  return result;
}

bool IsValidUTF8(VALUE str);

VALUE TagUTF8IfValid(VALUE str);

// NUM2ULL deliberately wraps negative Ruby integers. Check the sign before
// converting, then check the actual attribute type's bounds before narrowing.
// Like NUM2LL, this accepts Ruby's implicit integer conversion (to_int).
// No owning C++ locals may live here: every Ruby call can raise/longjmp.
template <typename Ty>
inline Ty CheckInteger(VALUE value) {
  static_assert(std::is_integral_v<Ty> && !std::is_same_v<Ty, bool>);
  static_assert(sizeof(Ty) <= sizeof(unsigned long long));
  if constexpr (std::is_unsigned_v<Ty>) {
    // Reject negative fractional inputs too, before to_int truncates to zero.
    if (RB_FLOAT_TYPE_P(value) && RFLOAT_VALUE(value) < 0)
      rb_raise(rb_eRangeError, "negative value for unsigned attribute");
  }
  VALUE integer = rb_to_int(value);
  if constexpr (std::is_signed_v<Ty>) {
    const long long number = NUM2LL(integer);
    if (number < static_cast<long long>((std::numeric_limits<Ty>::min)()) ||
        number > static_cast<long long>((std::numeric_limits<Ty>::max)()))
      rb_raise(rb_eRangeError, "integer attribute out of range");
    return static_cast<Ty>(number);
  } else {
    if ((RB_FIXNUM_P(integer) && FIX2LONG(integer) < 0) ||
        (RB_TYPE_P(integer, T_BIGNUM) && RBIGNUM_NEGATIVE_P(integer)))
      rb_raise(rb_eRangeError, "negative value for unsigned attribute");
    const unsigned long long number = NUM2ULL(integer);
    if (number > static_cast<unsigned long long>(
                     (std::numeric_limits<Ty>::max)()))
      rb_raise(rb_eRangeError, "integer attribute out of range");
    return static_cast<Ty>(number);
  }
}

// Integer accessors share a typed, destructor-free Ruby boundary. Separate
// GET/SET macros let ReadOnly export no setter body at all. Setup/finish carry
// the receiver and (for ATTR_EXC) its exception state; the C++ call alone runs
// in the inner scope.
#define BINDING_INT_GET(ty, cap, value_ty, setup, read, finish) \
  RB_FUNC(ty##_##cap) {                                        \
    setup;                                                     \
    CheckArgc(argc, 0);                                        \
    value_ty result = 0;                                       \
    {                                                          \
      const auto value = read;                                \
      if (value)                                               \
        result = *value;                                       \
    }                                                          \
    finish;                                                    \
    return WrapConstant(result);                              \
  }

#define BINDING_INT_SET(ty, cap, value_ty, validate, setup, write, finish) \
  RB_FUNC(ty##_##cap##Equal) {                                  \
    validate;                                                    \
    CheckArgc(argc, 1);                                          \
    VALUE value_arg = Qnil;                                     \
    ParseArgs(argc, argv, "o", &value_arg);                     \
    value_ty value = CheckInteger<value_ty>(value_arg);          \
    setup;                                                       \
    {                                                            \
      write;                                                     \
    }                                                            \
    finish;                                                      \
    return Qnil;                                                 \
  }

#define BINDING_ATTR_INT_TYPED_GET(ty, selfty, cap, value_ty)           \
  BINDING_INT_GET(ty, cap, value_ty,                                    \
                  auto* self_obj = GetSelfData<selfty>(self),          \
                  self_obj->Attr_##cap(), (void)0)
#define BINDING_ATTR_INT_TYPED_SET(ty, selfty, cap, value_ty)           \
  BINDING_INT_SET(ty, cap, value_ty,                                    \
                  (void)GetSelfData<selfty>(self),                    \
                  auto* self_obj = GetSelfData<selfty>(self),          \
                  self_obj->Attr_##cap(value), (void)0)
#define BINDING_ATTR_INT_TYPED(ty, selfty, cap, value_ty) \
  BINDING_ATTR_INT_TYPED_GET(ty, selfty, cap, value_ty)    \
  BINDING_ATTR_INT_TYPED_SET(ty, selfty, cap, value_ty)

#define BINDING_CLASS_ATTR_INT_TYPED_GET(ty, selfty, cap, value_ty) \
  BINDING_INT_GET(ty, cap, value_ty, (void)self,                     \
                  selfty::Attr_##cap(), (void)0)
#define BINDING_CLASS_ATTR_INT_TYPED_SET(ty, selfty, cap, value_ty) \
  BINDING_INT_SET(ty, cap, value_ty, (void)0, (void)self,            \
                  selfty::Attr_##cap(value), (void)0)
#define BINDING_CLASS_ATTR_INT_TYPED(ty, selfty, cap, value_ty) \
  BINDING_CLASS_ATTR_INT_TYPED_GET(ty, selfty, cap, value_ty)    \
  BINDING_CLASS_ATTR_INT_TYPED_SET(ty, selfty, cap, value_ty)

#define BINDING_ATTR_INT_TYPED_GET_EXC(ty, selfty, cap, value_ty)       \
  BINDING_INT_GET(ty, cap, value_ty,                                    \
                  urge::ExceptionState exception_state;              \
                  auto* self_obj = GetSelfData<selfty>(self),          \
                  self_obj->Attr_##cap(exception_state),             \
                  RaiseException(exception_state))
#define BINDING_ATTR_INT_TYPED_SET_EXC(ty, selfty, cap, value_ty)       \
  BINDING_INT_SET(ty, cap, value_ty,                                    \
                  (void)GetSelfData<selfty>(self),                    \
                  urge::ExceptionState exception_state;              \
                  auto* self_obj = GetSelfData<selfty>(self),          \
                  self_obj->Attr_##cap(exception_state, value),       \
                  RaiseException(exception_state))
#define BINDING_ATTR_INT_TYPED_EXC(ty, selfty, cap, value_ty) \
  BINDING_ATTR_INT_TYPED_GET_EXC(ty, selfty, cap, value_ty)    \
  BINDING_ATTR_INT_TYPED_SET_EXC(ty, selfty, cap, value_ty)

#define BINDING_CLASS_ATTR_INT_TYPED_GET_EXC(ty, selfty, cap, value_ty) \
  BINDING_INT_GET(ty, cap, value_ty,                                    \
                  urge::ExceptionState exception_state; (void)self,   \
                  selfty::Attr_##cap(exception_state),               \
                  RaiseException(exception_state))
#define BINDING_CLASS_ATTR_INT_TYPED_SET_EXC(ty, selfty, cap, value_ty) \
  BINDING_INT_SET(ty, cap, value_ty,                                    \
                  (void)0,                                            \
                  urge::ExceptionState exception_state; (void)self,   \
                  selfty::Attr_##cap(exception_state, value),         \
                  RaiseException(exception_state))
#define BINDING_CLASS_ATTR_INT_TYPED_EXC(ty, selfty, cap, value_ty) \
  BINDING_CLASS_ATTR_INT_TYPED_GET_EXC(ty, selfty, cap, value_ty)    \
  BINDING_CLASS_ATTR_INT_TYPED_SET_EXC(ty, selfty, cap, value_ty)

// Compatibility for existing generated/hand-written three-argument calls:
// infer the optional's value type instead of forcing every integer to int32_t.
#define BINDING_ATTR_INT(ty, selfty, cap)                           \
  BINDING_ATTR_INT_TYPED(ty, selfty, cap,                            \
      typename decltype(std::declval<selfty&>().Attr_##cap())::value_type)

#define BINDING_ATTR_FLOAT(ty, selfty, cap)            \
  RB_FUNC(ty##_##cap) {                                \
    auto* self_obj = GetSelfData<selfty>(self);        \
    CheckArgc(argc, 0);                                \
    double result = 0.0;                               \
    {                                                  \
      result = *self_obj->Attr_##cap();                \
    }                                                  \
    return rb_float_new(result);                       \
  }                                                    \
  RB_FUNC(ty##_##cap##Equal) {                         \
    auto* self_obj = GetSelfData<selfty>(self);        \
    CheckArgc(argc, 1);                                \
    double value = 0.0;                                \
    ParseArgs(argc, argv, "f", &value);                \
    {                                                  \
      self_obj->Attr_##cap(static_cast<float>(value)); \
    }                                                  \
    return Qnil;                                       \
  }

#define BINDING_ATTR_BOOL(ty, selfty, cap)      \
  RB_FUNC(ty##_##cap) {                         \
    auto* self_obj = GetSelfData<selfty>(self); \
    CheckArgc(argc, 0);                         \
    bool result = false;                        \
    {                                           \
      result = *self_obj->Attr_##cap();         \
    }                                           \
    return result ? Qtrue : Qfalse;             \
  }                                             \
  RB_FUNC(ty##_##cap##Equal) {                  \
    (void)GetSelfData<selfty>(self);             \
    CheckArgc(argc, 1);                         \
    bool value = false;                         \
    ParseArgs(argc, argv, "b", &value);         \
    auto* self_obj = GetSelfData<selfty>(self); \
    {                                           \
      self_obj->Attr_##cap(value != 0);         \
    }                                           \
    return Qnil;                                \
  }

#define BINDING_ATTR_VECTOR(ty, selfty, cap, elem)             \
  RB_FUNC(ty##_##cap) {                                        \
    auto* self_obj = GetSelfData<selfty>(self);                \
    CheckArgc(argc, 0);                                        \
    std::vector<elem>* result = nullptr;                       \
    {                                                          \
      result = new std::vector<elem>(*self_obj->Attr_##cap()); \
    }                                                          \
    return WrapOwnedVector(result);                               \
  }                                                            \
  RB_FUNC(ty##_##cap##Equal) {                                 \
    auto* self_obj = GetSelfData<selfty>(self);                \
    CheckArgc(argc, 1);                                        \
    VALUE value = Qnil;                                        \
    ParseArgs(argc, argv, "o", &value);                        \
    CheckVectorOf<elem>(value);                                \
    {                                                          \
      std::vector<elem> items = TakeVectorOf<elem>(value);     \
      self_obj->Attr_##cap(items);                             \
    }                                                          \
    return Qnil;                                               \
  }

#define BINDING_ATTR_OBJECT(ty, selfty, cap, objty, dataty, check) \
  RB_FUNC(ty##_##cap) {                                            \
    auto* self_obj = GetSelfData<selfty>(self);                    \
    CheckArgc(argc, 0);                                            \
    objty* result = nullptr;                                       \
    {                                                              \
      urge::RefPtr<objty> ptr = *self_obj->Attr_##cap();           \
      result = ptr.get();                                          \
      if (result)                                                  \
        result->AddRef();                                          \
    }                                                              \
    return WrapOwnedObject(result, dataty);                       \
  }                                                                \
  RB_FUNC(ty##_##cap##Equal) {                                     \
    auto* self_obj = GetSelfData<selfty>(self);                    \
    CheckArgc(argc, 1);                                            \
    VALUE value = Qnil;                                            \
    ParseArgs(argc, argv, "o", &value);                            \
    objty* object = check<objty>(value, dataty);                   \
    {                                                              \
      self_obj->Attr_##cap(object);                                \
    }                                                              \
    return Qnil;                                                   \
  }

#define BINDING_ATTR_OBJECT_REF_WITH_CACHE(ty, selfty, cap, objty, dataty, check, \
                                           get_cached, set_cached)             \
  RB_FUNC(ty##_##cap) {                                                          \
    (void)GetSelfData<selfty>(self);                                              \
    CheckArgc(argc, 0);                                                          \
    VALUE cached = get_cached(self, "_" #cap);                                   \
    auto* self_obj = GetSelfData<selfty>(self);                                   \
    objty* result = nullptr;                                                     \
    {                                                                            \
      urge::RefPtr<objty> ptr = *self_obj->Attr_##cap();                           \
      result = ptr.get();                                                         \
      if (result)                                                                \
        result->AddRef();                                                        \
    }                                                                            \
    if (!result && NIL_P(cached))                                                \
      return Qnil;                                                               \
    if (WrapperMatches(cached, result, dataty)) {                                 \
      result->Release();                                                         \
      return cached;                                                             \
    }                                                                            \
    VALUE object = WrapOwnedObject(result, dataty);                               \
    set_cached(self, "_" #cap, object);                                          \
    return object;                                                               \
  }                                                                              \
  RB_FUNC(ty##_##cap##Equal) {                                                     \
    auto* self_obj = GetSelfData<selfty>(self);                                   \
    CheckArgc(argc, 1);                                                          \
    VALUE value = Qnil;                                                          \
    ParseArgs(argc, argv, "o", &value);                                          \
    objty* object = check<objty>(value, dataty);                                  \
    rb_check_frozen(self);                                                       \
    self_obj->Attr_##cap(object);                                                \
    if (self_obj->Attr_##cap()->get() == object)                                 \
      set_cached(self, "_" #cap, value);                                         \
    return Qnil;                                                                 \
  }

#define BINDING_ATTR_OBJECT_REF(ty, selfty, cap, objty, dataty, check) \
  BINDING_ATTR_OBJECT_REF_WITH_CACHE(ty, selfty, cap, objty, dataty,    \
                                     check, rb_iv_get, rb_iv_set)

#define BINDING_DISPOSABLE_ATTR_OBJECT_REF(ty, selfty, cap, objty, dataty, check) \
  BINDING_ATTR_OBJECT_REF_WITH_CACHE(ty, selfty, cap, objty, dataty, check,   \
                                     GetDisposableAttribute,                 \
                                     SetDisposableAttribute)

#define BINDING_CLASS_ATTR_INT(ty, selfty, cap)                     \
  BINDING_CLASS_ATTR_INT_TYPED(ty, selfty, cap,                      \
      typename decltype(selfty::Attr_##cap())::value_type)

#define BINDING_CLASS_ATTR_FLOAT(ty, selfty, cap)    \
  RB_FUNC(ty##_##cap) {                              \
    CheckArgc(argc, 0);                              \
    double result = 0.0;                             \
    {                                                \
      result = *selfty::Attr_##cap();                \
    }                                                \
    return rb_float_new(result);                     \
  }                                                  \
  RB_FUNC(ty##_##cap##Equal) {                       \
    CheckArgc(argc, 1);                              \
    double value = 0.0;                              \
    ParseArgs(argc, argv, "f", &value);              \
    {                                                \
      selfty::Attr_##cap(static_cast<float>(value)); \
    }                                                \
    return Qnil;                                     \
  }

#define BINDING_CLASS_ATTR_BOOL(ty, selfty, cap) \
  RB_FUNC(ty##_##cap) {                          \
    CheckArgc(argc, 0);                          \
    bool result = false;                         \
    {                                            \
      result = *selfty::Attr_##cap();            \
    }                                            \
    return result ? Qtrue : Qfalse;              \
  }                                              \
  RB_FUNC(ty##_##cap##Equal) {                   \
    CheckArgc(argc, 1);                          \
    bool value = false;                          \
    ParseArgs(argc, argv, "b", &value);          \
    {                                            \
      selfty::Attr_##cap(value != 0);            \
    }                                            \
    return Qnil;                                 \
  }

#define BINDING_CLASS_ATTR_VECTOR(ty, selfty, cap, elem)     \
  RB_FUNC(ty##_##cap) {                                      \
    CheckArgc(argc, 0);                                      \
    std::vector<elem>* result = nullptr;                     \
    {                                                        \
      result = new std::vector<elem>(*selfty::Attr_##cap()); \
    }                                                        \
    return WrapOwnedVector(result);                               \
  }                                                          \
  RB_FUNC(ty##_##cap##Equal) {                               \
    CheckArgc(argc, 1);                                      \
    VALUE value = Qnil;                                      \
    ParseArgs(argc, argv, "o", &value);                      \
    CheckVectorOf<elem>(value);                              \
    {                                                        \
      std::vector<elem> items = TakeVectorOf<elem>(value);   \
      selfty::Attr_##cap(items);                             \
    }                                                        \
    return Qnil;                                             \
  }

#define BINDING_CLASS_ATTR_OBJECT(ty, selfty, cap, objty, dataty, check) \
  RB_FUNC(ty##_##cap) {                                                  \
    CheckArgc(argc, 0);                                                  \
    objty* result = nullptr;                                             \
    {                                                                    \
      urge::RefPtr<objty> ptr = *selfty::Attr_##cap();                   \
      result = ptr.get();                                                \
      if (result)                                                        \
        result->AddRef();                                                \
    }                                                                    \
    return WrapOwnedObject(result, dataty);                       \
  }                                                                      \
  RB_FUNC(ty##_##cap##Equal) {                                           \
    CheckArgc(argc, 1);                                                  \
    VALUE value = Qnil;                                                  \
    ParseArgs(argc, argv, "o", &value);                                  \
    objty* object = check<objty>(value, dataty);                         \
    {                                                                    \
      selfty::Attr_##cap(object);                                        \
    }                                                                    \
    return Qnil;                                                         \
  }

#define BINDING_ATTR_INT_EXC(ty, selfty, cap)                       \
  BINDING_ATTR_INT_TYPED_EXC(ty, selfty, cap,                        \
      typename decltype(std::declval<selfty&>().Attr_##cap(          \
          std::declval<urge::ExceptionState&>()))::value_type)

#define BINDING_CLASS_ATTR_INT_EXC(ty, selfty, cap)                 \
  BINDING_CLASS_ATTR_INT_TYPED_EXC(ty, selfty, cap,                  \
      typename decltype(selfty::Attr_##cap(                        \
          std::declval<urge::ExceptionState&>()))::value_type)

#define BINDING_ATTR_BOOL_EXC(ty, selfty, cap)         \
  RB_FUNC(ty##_##cap) {                                \
    urge::ExceptionState exception_state;              \
    auto* self_obj = GetSelfData<selfty>(self);        \
    CheckArgc(argc, 0);                                \
    bool result = false;                               \
    result = *self_obj->Attr_##cap(exception_state);   \
    RaiseException(exception_state);                   \
    return result ? Qtrue : Qfalse;                    \
  }                                                    \
  RB_FUNC(ty##_##cap##Equal) {                         \
    (void)GetSelfData<selfty>(self);                    \
    urge::ExceptionState exception_state;              \
    CheckArgc(argc, 1);                                \
    bool value = false;                                \
    ParseArgs(argc, argv, "b", &value);                \
    auto* self_obj = GetSelfData<selfty>(self);        \
    self_obj->Attr_##cap(exception_state, value != 0); \
    RaiseException(exception_state);                   \
    return Qnil;                                       \
  }

#define BINDING_ATTR_OBJECT_REF_EXC(ty, selfty, cap, objty, dataty, check) \
  RB_FUNC(ty##_##cap) {                                                    \
    urge::ExceptionState exception_state;                                  \
    auto* self_obj = GetSelfData<selfty>(self);                            \
    CheckArgc(argc, 0);                                                    \
    VALUE cached = rb_iv_get(self, "_" #cap);                              \
    objty* result = nullptr;                                               \
    {                                                                      \
      urge::RefPtr<objty> ptr = *self_obj->Attr_##cap(exception_state);    \
      result = ptr.get();                                                  \
      if (result)                                                          \
        result->AddRef();                                                  \
    }                                                                      \
    if (exception_state.HadException() && result)                        \
      result->Release();                                                 \
    RaiseException(exception_state);                                       \
    if (WrapperMatches(cached, result, dataty)) {                \
      if (result)                                                          \
        result->Release();                                                 \
      return cached;                                                       \
    }                                                                      \
    VALUE object = WrapOwnedObject(result, dataty);                   \
    rb_iv_set(self, "_" #cap, object);                                     \
    return object;                                                         \
  }                                                                        \
  RB_FUNC(ty##_##cap##Equal) {                                             \
    urge::ExceptionState exception_state;                                  \
    auto* self_obj = GetSelfData<selfty>(self);                            \
    CheckArgc(argc, 1);                                                    \
    VALUE value = Qnil;                                                    \
    ParseArgs(argc, argv, "o", &value);                                    \
    objty* object = check<objty>(value, dataty);                           \
    self_obj->Attr_##cap(exception_state, object);                         \
    RaiseException(exception_state);                                       \
    rb_iv_set(self, "_" #cap, value);                                      \
    return Qnil;                                                           \
  }

}
