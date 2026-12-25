// Copyright 2009, Squish Tech, LLC.
#include <string>

#include "xml_comment.h"
#include "xml_document.h"

#include "libxmljs.h"

namespace libxmljs {

// Per-env so each worker thread gets its own constructor reference.
Napi::FunctionReference &XmlComment::constructor(Napi::Env env) {
  return GetInstanceData(env)->comment;
}

XmlComment::XmlComment(const Napi::CallbackInfo& info)
    : Napi::ObjectWrap<XmlComment>(info) {
  // Zero-argument form: called from C++ factory. Caller sets xml_obj directly.
  if (info.Length() == 0) return;

  Napi::Env env = info.Env();

  // doc, content
  if (info.Length() < 1 || info[0].IsNull() || info[0].IsUndefined()) {
    Napi::Error::New(env, "document argument required")
        .ThrowAsJavaScriptException();
    return;
  }

  XmlDocument *document = UnwrapArg<XmlDocument>(info[0]);
  if (document == nullptr) {
    Napi::Error::New(env, "document argument must be an instance of Document")
        .ThrowAsJavaScriptException();
    return;
  }

  const char *content = nullptr;
  std::string content_buf;
  if (info.Length() > 1 && info[1].IsString()) {
    content_buf = info[1].As<Napi::String>().Utf8Value();
    content = content_buf.c_str();
  }

  xmlNode *comm = xmlNewDocComment(document->xml_obj, (const xmlChar *)content);
  this->bind(this, comm);

  // Keep a reference to the document JS object to prevent GC
  info.This().As<Napi::Object>().Set("document", info[0]);
}

// static
Napi::Object XmlComment::New(Napi::Env env, xmlNode *node) {
  return XmlNode::Wrap<XmlComment>(env, node);
}

Napi::Value XmlComment::Text(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() == 0) {
    return get_content(env);
  }

  std::string content;
  if (!ToUtf8(env, info[0], content)) {
    return env.Null();
  }
  set_content(content.c_str());
  return Value_();
}

void XmlComment::set_content(const char *content) {
  xmlNodeSetContent(xml_obj, (const xmlChar *)content);
}

Napi::Value XmlComment::get_content(Napi::Env env) {
  xmlChar *content = xmlNodeGetContent(xml_obj);
  if (content) {
    Napi::String ret = Napi::String::New(env, reinterpret_cast<const char *>(content));
    xmlFree(content);
    return ret;
  }
  return Napi::String::New(env, "");
}

// static
void XmlComment::Init(Napi::Env env, Napi::Object exports) {
  XmlNode::Define<XmlComment>(env, exports, "Comment", {
    InstanceMethod("namespace", &XmlNode::Guarded<&XmlNode::Namespace>),
    InstanceMethod("text", &XmlNode::Guarded<&XmlComment::Text>),
  });
}

} // namespace libxmljs
