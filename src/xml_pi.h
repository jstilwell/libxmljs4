// Copyright 2009, Squish Tech, LLC.
#ifndef SRC_XML_PI_H_
#define SRC_XML_PI_H_

#include "libxmljs.h"
#include "xml_node.h"

namespace libxmljs {

class XmlProcessingInstruction : public Napi::ObjectWrap<XmlProcessingInstruction>,
                                 public XmlNode {
public:
  using Napi::ObjectWrap<XmlProcessingInstruction>::Unwrap;
  static Napi::FunctionReference &constructor(Napi::Env env);

  XmlProcessingInstruction(const Napi::CallbackInfo& info);

  static void Init(Napi::Env env, Napi::Object exports);
  static Napi::Object New(Napi::Env env, xmlNode *node);

  // XmlNode virtual implementations
  Napi::Object Value_() override { return Napi::ObjectWrap<XmlProcessingInstruction>::Value(); }
  void Ref_() override { Napi::ObjectWrap<XmlProcessingInstruction>::Ref(); }
  void Unref_() override { Napi::ObjectWrap<XmlProcessingInstruction>::Unref(); }

  // Own methods
  Napi::Value Name(const Napi::CallbackInfo& info);
  Napi::Value Text(const Napi::CallbackInfo& info);

private:
  void set_name(const char *name);
  Napi::Value get_name(Napi::Env env);
  void set_content(const char *content);
  Napi::Value get_content(Napi::Env env);
};

} // namespace libxmljs

#endif // SRC_XML_PI_H_
