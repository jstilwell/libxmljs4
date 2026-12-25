// Copyright 2009, Squish Tech, LLC.
#include <string>

#include "xml_document.h"
#include "xml_pi.h"

#include "libxmljs.h"

namespace libxmljs {

// Per-env so each worker thread gets its own constructor reference.
Napi::FunctionReference &XmlProcessingInstruction::constructor(Napi::Env env) {
  return GetInstanceData(env)->pi;
}

XmlProcessingInstruction::XmlProcessingInstruction(const Napi::CallbackInfo& info)
    : Napi::ObjectWrap<XmlProcessingInstruction>(info) {
  // Zero-argument form: called from C++ factory. Caller sets xml_obj directly.
  if (info.Length() == 0) return;

  Napi::Env env = info.Env();

  // doc, name[, content]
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

  if (info.Length() < 2 || !info[1].IsString()) {
    Napi::Error::New(env, "name argument must be of type string")
        .ThrowAsJavaScriptException();
    return;
  }

  if (info.Length() > 2 && !info[2].IsString() &&
      !info[2].IsNull() && !info[2].IsUndefined()) {
    Napi::Error::New(env, "content argument must be of type string")
        .ThrowAsJavaScriptException();
    return;
  }

  std::string name_buf = info[1].As<Napi::String>().Utf8Value();

  const char *content = nullptr;
  std::string content_buf;
  if (info.Length() > 2 && info[2].IsString()) {
    content_buf = info[2].As<Napi::String>().Utf8Value();
    content = content_buf.c_str();
  }

  xmlNode *pi = xmlNewDocPI(document->xml_obj,
                            (const xmlChar *)name_buf.c_str(),
                            (const xmlChar *)content);
  this->bind(this, pi);

  // Keep a reference to the document JS object to prevent GC
  info.This().As<Napi::Object>().Set("document", info[0]);
}

// static
Napi::Object XmlProcessingInstruction::New(Napi::Env env, xmlNode *node) {
  return XmlNode::Wrap<XmlProcessingInstruction>(env, node);
}

Napi::Value XmlProcessingInstruction::Name(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() == 0) {
    return get_name(env);
  }

  std::string name;
  if (!ToUtf8(env, info[0], name)) {
    return env.Null();
  }
  set_name(name.c_str());
  return Value_();
}

Napi::Value XmlProcessingInstruction::Text(const Napi::CallbackInfo& info) {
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

void XmlProcessingInstruction::set_name(const char *name) {
  xmlNodeSetName(xml_obj, (const xmlChar *)name);
}

Napi::Value XmlProcessingInstruction::get_name(Napi::Env env) {
  if (xml_obj->name) {
    return Napi::String::New(env, reinterpret_cast<const char *>(xml_obj->name));
  }
  return env.Undefined();
}

void XmlProcessingInstruction::set_content(const char *content) {
  xmlNodeSetContent(xml_obj, (const xmlChar *)content);
}

Napi::Value XmlProcessingInstruction::get_content(Napi::Env env) {
  xmlChar *content = xmlNodeGetContent(xml_obj);
  if (content) {
    Napi::String ret = Napi::String::New(env, reinterpret_cast<const char *>(content));
    xmlFree(content);
    return ret;
  }
  return Napi::String::New(env, "");
}

// static
void XmlProcessingInstruction::Init(Napi::Env env, Napi::Object exports) {
  XmlNode::Define<XmlProcessingInstruction>(env, exports, "ProcessingInstruction", {
    InstanceMethod("namespace", &XmlNode::Guarded<&XmlNode::Namespace>),
    InstanceMethod("name", &XmlNode::Guarded<&XmlProcessingInstruction::Name>),
    InstanceMethod("text", &XmlNode::Guarded<&XmlProcessingInstruction::Text>),
  });
}

} // namespace libxmljs
