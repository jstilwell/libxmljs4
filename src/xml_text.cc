// Copyright 2009, Squish Tech, LLC.
#include <cstring>
#include <string>

#include "xml_document.h"
#include "xml_node.h"
#include "xml_text.h"

#include "libxmljs.h"

namespace libxmljs {

// Per-env so each worker thread gets its own constructor reference.
Napi::FunctionReference &XmlText::constructor(Napi::Env env) {
  return GetInstanceData(env)->text;
}

XmlText::XmlText(const Napi::CallbackInfo& info)
    : Napi::ObjectWrap<XmlText>(info) {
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

  if (info.Length() < 2 || (!info[1].IsString() && !info[1].IsNull() && !info[1].IsUndefined())) {
    Napi::Error::New(env, "content argument must be of type string")
        .ThrowAsJavaScriptException();
    return;
  }

  const char *content = nullptr;
  std::string content_buf;
  if (info.Length() > 1 && info[1].IsString()) {
    content_buf = info[1].As<Napi::String>().Utf8Value();
    content = content_buf.c_str();
  }

  xmlNode *textNode = xmlNewDocText(document->xml_obj, (const xmlChar *)content);
  this->bind(this, textNode);

  // Keep a reference to the document JS object to prevent GC
  info.This().As<Napi::Object>().Set("document", info[0]);
}

// static
Napi::Object XmlText::New(Napi::Env env, xmlNode *node) {
  return XmlNode::Wrap<XmlText>(env, node);
}

Napi::Value XmlText::Text(const Napi::CallbackInfo& info) {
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

Napi::Value XmlText::Path(const Napi::CallbackInfo& info) {
  return get_path(info.Env());
}

Napi::Value XmlText::Name(const Napi::CallbackInfo& info) {
  if (info.Length() == 0) {
    return get_name(info.Env());
  }
  return Value_();
}

Napi::Value XmlText::NextElement(const Napi::CallbackInfo& info) {
  return get_next_element(info.Env());
}

Napi::Value XmlText::PrevElement(const Napi::CallbackInfo& info) {
  return get_prev_element(info.Env());
}

void XmlText::set_content(const char *content) {
  xmlChar *encoded =
      xmlEncodeSpecialChars(xml_obj->doc, (const xmlChar *)content);
  xmlNodeSetContent(xml_obj, encoded);
  xmlFree(encoded);
}

Napi::Value XmlText::get_content(Napi::Env env) {
  xmlChar *content = xmlNodeGetContent(xml_obj);
  if (content) {
    Napi::String ret = Napi::String::New(env, reinterpret_cast<const char *>(content));
    xmlFree(content);
    return ret;
  }
  return Napi::String::New(env, "");
}

Napi::Value XmlText::get_name(Napi::Env env) {
  if (xml_obj->name) {
    return Napi::String::New(env, reinterpret_cast<const char *>(xml_obj->name));
  }
  return env.Undefined();
}

Napi::Value XmlText::get_path(Napi::Env env) {
  xmlChar *path = xmlGetNodePath(xml_obj);
  const char *return_path = path ? reinterpret_cast<char *>(path) : "";
  int str_len = xmlStrlen((const xmlChar *)return_path);
  Napi::String js_obj = Napi::String::New(env, return_path, str_len);
  xmlFree(path);
  return js_obj;
}

Napi::Value XmlText::get_next_element(Napi::Env env) {
  xmlNode *sibling = xml_obj->next;
  if (!sibling) return env.Null();

  while (sibling && sibling->type != XML_ELEMENT_NODE)
    sibling = sibling->next;

  if (sibling) {
    return XmlNode::New(env, sibling);
  }
  return env.Null();
}

Napi::Value XmlText::get_prev_element(Napi::Env env) {
  xmlNode *sibling = xml_obj->prev;
  if (!sibling) return env.Null();

  while (sibling && sibling->type != XML_ELEMENT_NODE) {
    sibling = sibling->prev;
  }

  if (sibling) {
    return XmlNode::New(env, sibling);
  }
  return env.Null();
}

// static
void XmlText::Init(Napi::Env env, Napi::Object exports) {
  XmlNode::Define<XmlText>(env, exports, "Text", {
    InstanceMethod("namespace", &XmlNode::Guarded<&XmlNode::Namespace>),
    InstanceMethod("nextElement", &XmlNode::Guarded<&XmlText::NextElement>),
    InstanceMethod("prevElement", &XmlNode::Guarded<&XmlText::PrevElement>),
    InstanceMethod("text", &XmlNode::Guarded<&XmlText::Text>),
    InstanceMethod("path", &XmlNode::Guarded<&XmlText::Path>),
    InstanceMethod("name", &XmlNode::Guarded<&XmlText::Name>),
    InstanceMethod("addPrevSibling", &XmlNode::Guarded<&XmlNode::AddPrevSibling>),
    InstanceMethod("addNextSibling", &XmlNode::Guarded<&XmlNode::AddNextSibling>),
    InstanceMethod("replace", &XmlNode::Guarded<&XmlNode::Replace>),
  });
}

} // namespace libxmljs
