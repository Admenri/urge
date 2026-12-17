#ifndef RUBY_URGE_MARSHAL_H
#define RUBY_URGE_MARSHAL_H

#include "ruby/internal/dllexport.h"
#include "ruby/internal/value.h"

RBIMPL_SYMBOL_EXPORT_BEGIN()

typedef VALUE (*rb_urge_marshal_func)(int argc, VALUE *argv, VALUE self);
void rb_urge_set_bitmap_marshal(VALUE klass, rb_urge_marshal_func dump,
                                rb_urge_marshal_func load);

RBIMPL_SYMBOL_EXPORT_END()

#endif
