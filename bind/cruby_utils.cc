#include "cruby_utils.h"

#include <algorithm>

#include "bind/autogen/binding_bitmap.h"
#include "bind/autogen/binding_plane.h"
#include "bind/autogen/binding_sprite.h"
#include "bind/autogen/binding_tilemap_xp.h"
#include "bind/autogen/binding_tilemap_vx.h"
#include "bind/autogen/binding_viewport.h"
#include "bind/autogen/binding_window_xp.h"
#include "bind/autogen/binding_window_vx.h"

#include "core/canvas/bitmap.h"
#include "core/common/native_memory_usage.h"
#include "core/scene/plane.h"
#include "core/scene/sprite.h"
#include "core/scene/tilemap_xp.h"
#include "core/scene/tilemap_vx.h"
#include "core/scene/viewport.h"
#include "core/scene/window_xp.h"
#include "core/scene/window_vx.h"

namespace binding {

namespace {
struct LegacyDisposableType {
  const rb_data_type_t* type;
  const char* name;
  bool (*is_disposed)(void*);
};

template <typename T>
bool IsDisposed(void* ptr) {
  return static_cast<T*>(static_cast<urge::Object*>(ptr))->IsDisposed();
}

const LegacyDisposableType* LegacyType(VALUE object) {
  static const LegacyDisposableType types[] = {
      {&kSpriteDataType, "sprite", IsDisposed<urge::Sprite>},
      {&kPlaneDataType, "plane", IsDisposed<urge::Plane>},
      {&kWindowXPDataType, "window", IsDisposed<urge::WindowXP>},
      {&kWindowVXDataType, "window", IsDisposed<urge::WindowVX>},
      {&kTilemapXPDataType, "tilemap", IsDisposed<urge::TilemapXP>},
      {&kTilemapVXDataType, "tilemap", IsDisposed<urge::TilemapVX>},
      {&kViewportDataType, "viewport", IsDisposed<urge::Viewport>},
      {&kBitmapDataType, "bitmap", IsDisposed<urge::Bitmap>},
  };
  for (auto* actual = RTYPEDDATA_TYPE(object); actual; actual = actual->parent)
    for (const auto& type : types)
      if (actual == type.type)
        return &type;
  return nullptr;
}
}  // namespace

bool IsLegacyDisposable(VALUE self) {
  return LegacyType(self) != nullptr;
}

[[noreturn]] void RaiseMissingInstanceData(VALUE self) {
  // RGSS treats allocated instances whose initialize skipped super as disposed.
  if (const auto* type = LegacyType(self))
    rb_raise(g_rgss_exception, "disposed %s", type->name);
  rb_raise(rb_eRuntimeError, "invalid instance data: missing call to super?");
}

void CheckDisposedInstanceData(VALUE self) {
  // Keep URGE extension types on their existing lifecycle contract.
  const auto* type = LegacyType(self);
  if (type && type->is_disposed(GetNativeWrapper(self)->object))
    rb_raise(g_rgss_exception, "disposed %s", type->name);
}

VALUE GetDisposableAttribute(VALUE self, const char* name) {
  auto* wrapper = GetNativeWrapper(self);
  const VALUE cache = wrapper ? wrapper->disposable_attributes : Qnil;
  return NIL_P(cache) ? Qnil : rb_hash_aref(cache, ID2SYM(rb_intern(name)));
}

void SetDisposableAttribute(VALUE self, const char* name, VALUE value) {
  VALUE cache = GetNativeWrapper(self)->disposable_attributes;
  if (NIL_P(cache)) {
    if (NIL_P(value) || OBJ_FROZEN(self))
      return;
    cache = rb_hash_new();
    RB_OBJ_WRITE(self, &GetNativeWrapper(self)->disposable_attributes, cache);
  }
  // Node.parent and the RGSS viewport accessors refer to one native parent.
  // Drop the other key so assigning through either cannot pin an old parent.
  if (std::strcmp(name, "_Parent") == 0)
    rb_hash_delete(cache, ID2SYM(rb_intern("_Viewport")));
  else if (std::strcmp(name, "_Viewport") == 0)
    rb_hash_delete(cache, ID2SYM(rb_intern("_Parent")));
  const VALUE key = ID2SYM(rb_intern(name));
  if (NIL_P(value))
    rb_hash_delete(cache, key);
  else
    rb_hash_aset(cache, key, value);
}

void ClearDisposableAttributes(VALUE self) {
  if (auto* wrapper = GetNativeWrapper(self))
    RB_OBJ_WRITE(self, &wrapper->disposable_attributes, Qnil);
}

namespace {

struct NativeTransfer {
  VALUE self;
  VALUE klass;
  urge::Object* object;
  const rb_data_type_t* type;
  NativeWrapper* pending_wrapper = nullptr;
};

VALUE FinishNativeTransfer(VALUE raw) {
  auto& transfer = *reinterpret_cast<NativeTransfer*>(raw);
  VALUE self = transfer.self;
  if (NIL_P(self)) {
    VALUE klass = transfer.klass;
    if (NIL_P(klass))
      klass = rb_const_get(rb_cObject, rb_intern(transfer.type->wrap_struct_name));
    self = rb_obj_alloc(klass);
  }
  CheckInitializer(self, *transfer.type);

  auto* wrapper = static_cast<NativeWrapper*>(ruby_xmalloc(sizeof(NativeWrapper)));
  transfer.pending_wrapper = wrapper;
  // Allocating the wrapper can run GC. Read the slot and recheck the
  // receiver after allocation, before committing either ownership change.
  CheckInitializer(self, *transfer.type);
  auto* previous = GetNativeWrapper(self);
  *wrapper = {transfer.object, self};
  RTYPEDDATA_DATA(self) = wrapper;
  transfer.object->set_script_tag(reinterpret_cast<std::uintptr_t>(wrapper));
  transfer.object = nullptr;
  transfer.pending_wrapper = nullptr;
  ReleaseDataType(previous);

  SyncNativeMemoryUsage();
  return self;
}

VALUE TransferNativeObject(VALUE self, VALUE klass, urge::Object* object,
                           const rb_data_type_t& type) {
  if (!object)
    return self;
  NativeTransfer transfer{self, klass, object, &type};
  const VALUE raw = reinterpret_cast<VALUE>(&transfer);
  return rb_ensure(
      FinishNativeTransfer, raw,
      [](VALUE raw) -> VALUE {
        auto& transfer = *reinterpret_cast<NativeTransfer*>(raw);
        if (transfer.pending_wrapper)
          ruby_xfree(transfer.pending_wrapper);
        if (transfer.object)
          transfer.object->Release();
        return Qnil;
      },
      raw);
}

}  // namespace

void SyncNativeMemoryUsage() {
  // Called on the VM thread. Native resources, including those released by
  // dfree or a worker, never call a Ruby allocator or GC API themselves.
  static ssize_t reported = 0;
  constexpr auto limit = (std::numeric_limits<ssize_t>::max)();
  const auto current = static_cast<ssize_t>(std::min(
      urge::NativeMemoryUsage::Total(), static_cast<std::uint64_t>(limit)));
  if (current != reported) {
    const auto delta = current - reported;
    reported = current;
    rb_gc_adjust_memory_usage(delta);
  }
}

VALUE AttachOwnedObject(VALUE self, urge::Object* object,
                        const rb_data_type_t& type) {
  return TransferNativeObject(self, Qnil, object, type);
}

VALUE LoadOwnedObject(VALUE klass, urge::Object* object,
                      const rb_data_type_t& type) {
  return TransferNativeObject(Qnil, klass, object, type);
}

VALUE WrapOwnedObject(urge::Object* object, const rb_data_type_t& type) {
  if (!object)
    return Qnil;
  auto* cached = reinterpret_cast<NativeWrapper*>(object->script_tag());
  if (cached && !rb_objspace_garbage_object_p(cached->self) &&
      WrapperMatches(cached->self, object, type)) {
    const VALUE self = cached->self;
    object->Release();
    SyncNativeMemoryUsage();
    return self;
  }
  return LoadOwnedObject(Qnil, object, type);
}

VALUE WrapOwnedString(std::string* value, bool binary) {
  struct StringTransfer {
    std::string* value;
    bool binary;
  } transfer{value, binary};
  return rb_ensure(
      [](VALUE raw) -> VALUE {
        const auto& transfer = *reinterpret_cast<StringTransfer*>(raw);
        return rb_enc_str_new(
            transfer.value->data(), static_cast<long>(transfer.value->size()),
            transfer.binary ? rb_ascii8bit_encoding() : rb_utf8_encoding());
      },
      reinterpret_cast<VALUE>(&transfer),
      [](VALUE raw) -> VALUE {
        delete reinterpret_cast<StringTransfer*>(raw)->value;
        return Qnil;
      },
      reinterpret_cast<VALUE>(&transfer));
}

VALUE g_reset_exception = Qnil;
VALUE g_rgss_exception = Qnil;

void RegisterRGSSExceptionRoots() {
  rb_gc_register_address(&g_reset_exception);
  rb_gc_register_address(&g_rgss_exception);
}

void ArgcError(int argc) {
  rb_raise(rb_eArgError, "wrong number of arguments (given %d)", argc);
}

bool IsValidUTF8(VALUE str) {
  const auto* p = reinterpret_cast<const unsigned char*>(RSTRING_PTR(str));
  const long len = RSTRING_LEN(str);
  long i = 0;
  while (i < len) {
    const unsigned char c = p[i];
    long n;
    if (c < 0x80) {
      n = 1;
    } else if ((c & 0xE0) == 0xC0) {
      n = 2;
    } else if ((c & 0xF0) == 0xE0) {
      n = 3;
    } else if ((c & 0xF8) == 0xF0) {
      n = 4;
    } else {
      return false;
    }
    if (i + n > len)
      return false;
    for (long j = 1; j < n; ++j)
      if ((p[i + j] & 0xC0) != 0x80)
        return false;
    if (n == 2 && p[i] < 0xC2)
      return false;
    if (n == 3 && p[i] == 0xE0 && p[i + 1] < 0xA0)
      return false;
    if (n == 3 && p[i] == 0xED && p[i + 1] >= 0xA0)
      return false;
    if (n == 4 && p[i] == 0xF0 && p[i + 1] < 0x90)
      return false;
    if (n == 4 && p[i] > 0xF4)
      return false;
    if (n == 4 && p[i] == 0xF4 && p[i + 1] >= 0x90)
      return false;
    i += n;
  }
  return true;
}

VALUE TagUTF8IfValid(VALUE str) {
  if (RB_TYPE_P(str, T_STRING) && !OBJ_FROZEN(str) &&
      rb_enc_get_index(str) != rb_utf8_encindex() && IsValidUTF8(str))
    rb_enc_associate_index(str, rb_utf8_encindex());
  return str;
}

int ParseArgs(int argc, VALUE* argv, const char* fmt, ...) {
  va_list args_iter;
  bool is_arg_optional = false;
  int count = 0;
  const char* ch = fmt;

  va_start(args_iter, fmt);

  while (*ch) {
    if (*ch != '|' && argc <= count) {
      if (!is_arg_optional)
        rb_raise(rb_eArgError, "wrong number of arguments");
      break;
    }

    VALUE arg_element = argv[count];
    switch (*ch) {
      case 'o': {
        VALUE* ptr = va_arg(args_iter, VALUE*);
        *ptr = arg_element;
      }
        ++count;
        break;
      case 'i': {
        int32_t* ptr = va_arg(args_iter, int32_t*);
        switch (rb_type(arg_element)) {
          case RUBY_T_FLOAT:
          case RUBY_T_BIGNUM:
          case RUBY_T_FIXNUM:
            *ptr = NUM2INT(arg_element);
            break;
          default:
            rb_raise(rb_eTypeError, "Argument %d: Expected int32 fixnum",
                     count);
        }
      }
        ++count;
        break;
      case 'u': {
        uint32_t* ptr = va_arg(args_iter, uint32_t*);
        switch (rb_type(arg_element)) {
          case RUBY_T_FLOAT:
          case RUBY_T_BIGNUM:
          case RUBY_T_FIXNUM:
            *ptr = NUM2UINT(arg_element);
            break;
          default:
            rb_raise(rb_eTypeError, "Argument %d: Expected uint32 fixnum",
                     count);
        }
      }
        ++count;
        break;
      case 'l': {
        int64_t* ptr = va_arg(args_iter, int64_t*);
        switch (rb_type(arg_element)) {
          case RUBY_T_FLOAT:
          case RUBY_T_BIGNUM:
          case RUBY_T_FIXNUM:
            *ptr = NUM2LL(arg_element);
            break;
          default:
            rb_raise(rb_eTypeError, "Argument %d: Expected int64 fixnum",
                     count);
        }
      }
        ++count;
        break;
      case 'p': {
        uint64_t* ptr = va_arg(args_iter, uint64_t*);
        switch (rb_type(arg_element)) {
          case RUBY_T_FLOAT:
          case RUBY_T_BIGNUM:
          case RUBY_T_FIXNUM:
            *ptr = NUM2ULL(arg_element);
            break;
          default:
            rb_raise(rb_eTypeError, "Argument %d: Expected uint64 fixnum",
                     count);
        }
      }
        ++count;
        break;
      case 's': {
        VALUE str = rb_obj_as_string(arg_element);
        std::string* ptr = va_arg(args_iter, std::string*);
        *ptr = std::string(RSTRING_PTR(str), RSTRING_LEN(str));
      }
        ++count;
        break;
      case 'z': {
        const char** ptr = va_arg(args_iter, const char**);
        *ptr = StringValueCStr(arg_element);
      }
        ++count;
        break;
      case 'f': {
        double* ptr = va_arg(args_iter, double*);

        switch (rb_type(arg_element)) {
          case RUBY_T_FLOAT:
            *ptr = RFLOAT_VALUE(arg_element);
            break;
          case RUBY_T_FIXNUM:
            *ptr = FIX2INT(arg_element);
            break;
          default:
            rb_raise(rb_eTypeError, "Argument %d: Expected float", count);
        }
      }
        ++count;
        break;
      case 'b': {
        bool* ptr = va_arg(args_iter, bool*);
        switch (rb_type(arg_element)) {
          case RUBY_T_TRUE:
            *ptr = true;
            break;
          case RUBY_T_FALSE:
          case RUBY_T_NIL:
            *ptr = false;
            break;
          case RUBY_T_FIXNUM:
            *ptr = FIX2INT(arg_element);
            break;
          default:
            rb_warning("Warning: Argument %d: Expected bool", count);
            *ptr = true;
            break;
        }
      }
        ++count;
        break;
      case 'n': {
        std::string* ptr = va_arg(args_iter, std::string*);
        switch (rb_type(arg_element)) {
          case RUBY_T_SYMBOL:
            *ptr = std::string(rb_id2name(SYM2ID(arg_element)));
            break;
          case RUBY_T_STRING:
            *ptr =
                std::string(RSTRING_PTR(arg_element), RSTRING_LEN(arg_element));
            break;
          default:
            rb_raise(rb_eTypeError, "Argument %d: Expected symbol", count);
        }
      }
        ++count;
        break;
      case 'r': {
        void** ptr = va_arg(args_iter, void**);
        switch (rb_type(arg_element)) {
          case RUBY_T_STRING:
            *ptr = RSTRING_PTR(arg_element);
            break;
          default:
            rb_raise(rb_eTypeError, "Argument %d: Expected raw string buffer",
                     count);
        }
      }
        ++count;
        break;
      case '|':
        is_arg_optional = true;
        break;
      default:
        rb_raise(rb_eFatal, "Invalid argument specifier %c", *ch);
    }

    ch++;
  }

  va_end(args_iter);

  return count;
}

}
