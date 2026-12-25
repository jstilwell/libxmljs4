// Copyright 2009, Squish Tech, LLC.
#ifndef SRC_XML_ATTRIBUTE_H_
#define SRC_XML_ATTRIBUTE_H_

#include "libxmljs.h"
#include "xml_node.h"

namespace libxmljs {

class XmlElement;

class XmlAttribute : public Napi::ObjectWrap<XmlAttribute>, public XmlNode {
public:
  using Napi::ObjectWrap<XmlAttribute>::Unwrap;
  static Napi::FunctionReference &constructor(Napi::Env env);

  XmlAttribute(const Napi::CallbackInfo& info);

  static void Init(Napi::Env env, Napi::Object exports);

  // Factory: wrap an existing xmlAttr
  static Napi::Value New(Napi::Env env, xmlAttr *attr);

  // XmlNode virtual implementations
  Napi::Object Value_() override { return Napi::ObjectWrap<XmlAttribute>::Value(); }
  void Ref_() override { Napi::ObjectWrap<XmlAttribute>::Ref(); }
  void Unref_() override { Napi::ObjectWrap<XmlAttribute>::Unref(); }

  // Own methods
  Napi::Value Name(const Napi::CallbackInfo& info);
  Napi::Value GetValue(const Napi::CallbackInfo& info);
  Napi::Value Node(const Napi::CallbackInfo& info);
  Napi::Value GetNamespace(const Napi::CallbackInfo& info);

private:
  Napi::Value get_name(Napi::Env env);
  Napi::Value get_value(Napi::Env env);
  void set_value(const char *value);
  Napi::Value get_element(Napi::Env env);
  Napi::Value get_attr_namespace(Napi::Env env);
};

} // namespace libxmljs

#endif // SRC_XML_ATTRIBUTE_H_
