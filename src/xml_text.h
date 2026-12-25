// Copyright 2009, Squish Tech, LLC.
#ifndef SRC_XML_TEXT_H_
#define SRC_XML_TEXT_H_

#include "libxmljs.h"
#include "xml_node.h"

namespace libxmljs {

class XmlText : public Napi::ObjectWrap<XmlText>, public XmlNode {
public:
  using Napi::ObjectWrap<XmlText>::Unwrap;
  static Napi::FunctionReference &constructor(Napi::Env env);

  XmlText(const Napi::CallbackInfo& info);

  static void Init(Napi::Env env, Napi::Object exports);
  static Napi::Object New(Napi::Env env, xmlNode *node);

  // XmlNode virtual implementations
  Napi::Object Value_() override { return Napi::ObjectWrap<XmlText>::Value(); }
  void Ref_() override { Napi::ObjectWrap<XmlText>::Ref(); }
  void Unref_() override { Napi::ObjectWrap<XmlText>::Unref(); }

  // Own methods
  Napi::Value Text(const Napi::CallbackInfo& info);
  Napi::Value Path(const Napi::CallbackInfo& info);
  Napi::Value Name(const Napi::CallbackInfo& info);
  Napi::Value NextElement(const Napi::CallbackInfo& info);
  Napi::Value PrevElement(const Napi::CallbackInfo& info);

private:
  Napi::Value get_next_element(Napi::Env env);
  Napi::Value get_prev_element(Napi::Env env);
  Napi::Value get_content(Napi::Env env);
  Napi::Value get_path(Napi::Env env);
  Napi::Value get_name(Napi::Env env);
  void set_content(const char *content);
};

} // namespace libxmljs

#endif // SRC_XML_TEXT_H_
