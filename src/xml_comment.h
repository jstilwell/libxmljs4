// Copyright 2009, Squish Tech, LLC.
#ifndef SRC_XML_COMMENT_H_
#define SRC_XML_COMMENT_H_

#include "libxmljs.h"
#include "xml_node.h"

namespace libxmljs {

class XmlComment : public Napi::ObjectWrap<XmlComment>, public XmlNode {
public:
  using Napi::ObjectWrap<XmlComment>::Unwrap;
  static Napi::FunctionReference &constructor(Napi::Env env);

  XmlComment(const Napi::CallbackInfo& info);

  static void Init(Napi::Env env, Napi::Object exports);
  static Napi::Object New(Napi::Env env, xmlNode *node);

  // XmlNode virtual implementations
  Napi::Object Value_() override { return Napi::ObjectWrap<XmlComment>::Value(); }
  void Ref_() override { Napi::ObjectWrap<XmlComment>::Ref(); }
  void Unref_() override { Napi::ObjectWrap<XmlComment>::Unref(); }

  // Own methods
  Napi::Value Text(const Napi::CallbackInfo& info);

private:
  void set_content(const char *content);
  Napi::Value get_content(Napi::Env env);
};

} // namespace libxmljs

#endif // SRC_XML_COMMENT_H_
