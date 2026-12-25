// Copyright 2009, Squish Tech, LLC.

#include <cstring>
#include <string>

#include "xml_document.h"
#include "xml_namespace.h"
#include "xml_node.h"

#include "libxmljs.h"

namespace libxmljs {

// Per-env so each worker thread gets its own constructor reference.
Napi::FunctionReference &XmlNamespace::constructor(Napi::Env env) {
  return GetInstanceData(env)->ns;
}

// JS constructor: new Namespace(node, prefix, href)
// Also invoked with zero arguments from the C++ factory path (XmlNamespace::New)
// followed immediately by initFromNative().
XmlNamespace::XmlNamespace(const Napi::CallbackInfo& info)
    : Napi::ObjectWrap<XmlNamespace>(info), xml_obj(nullptr) {
  LiveObjects<XmlNamespace>()[this] = this;

  // Zero-argument form: C++ factory path — caller will call initFromNative().
  if (info.Length() == 0) {
    return;
  }

  Napi::Env env = info.Env();

  if (!info[0].IsObject()) {
    Napi::Error::New(env, "You must provide a node to attach this namespace to")
        .ThrowAsJavaScriptException();
    return;
  }

  XmlNode *node = XmlNode::Unwrap(info[0]);
  if (!node || !has_element_fields(node->xml_obj)) {
    Napi::Error::New(env, "You must provide a valid node object")
        .ThrowAsJavaScriptException();
    return;
  }

  const char *prefix_str = nullptr;
  const char *href_str = nullptr;

  std::string prefix_buf, href_buf;

  if (info.Length() > 1 && info[1].IsString()) {
    prefix_buf = info[1].As<Napi::String>().Utf8Value();
    prefix_str = prefix_buf.c_str();
  }

  if (info.Length() > 2 && info[2].IsString()) {
    href_buf = info[2].As<Napi::String>().Utf8Value();
    href_str = href_buf.c_str();
  }

  if (!href_str) {
    Napi::Error::New(env, "You must provide an href for the namespace")
        .ThrowAsJavaScriptException();
    return;
  }

  xmlNs *ns = xmlNewNs(node->xml_obj,
                       reinterpret_cast<const xmlChar *>(href_str),
                       prefix_str
                           ? reinterpret_cast<const xmlChar *>(prefix_str)
                           : nullptr);
  if (ns == nullptr) {
    Napi::Error::New(env, "Could not create namespace (is the prefix already "
                          "declared on this node?)")
        .ThrowAsJavaScriptException();
    return;
  }

  initFromNative(ns);
}

XmlNamespace::~XmlNamespace() {
  LiveObjects<XmlNamespace>().erase(this);
  if (xml_obj == nullptr) {
    return;
  }
  if (xml_obj->_private == this) {
    // Still part of a document, which frees it.
    xml_obj->_private = nullptr;
  } else {
    xmlFreeNs(xml_obj);
  }
}

void XmlNamespace::initFromNative(xmlNs *ns) {
  xml_obj = ns;
  xml_obj->_private = this;
}

void XmlNamespace::keep_copy() {
  xmlNs *original = xml_obj;
  original->_private = nullptr;
  // Not xmlCopyNamespace(), which refuses the predefined `xml` namespace.
  xml_obj = static_cast<xmlNs *>(xmlMalloc(sizeof(xmlNs)));
  if (xml_obj != nullptr) {
    memset(xml_obj, 0, sizeof(xmlNs));
    xml_obj->type = XML_LOCAL_NAMESPACE;
    xml_obj->href = xmlStrdup(original->href);
    xml_obj->prefix = xmlStrdup(original->prefix);
  }
}

// static
Napi::Object XmlNamespace::New(Napi::Env env, xmlNs *ns) {
  if (ns->_private) {
    XmlNamespace *existing = static_cast<XmlNamespace *>(ns->_private);
    // Reuse the wrapper only while its JS object is alive. A collected but
    // not yet finalized wrapper is detached so it leaves `ns` alone.
    if (!existing->Value().IsEmpty()) {
      return existing->Value();
    }
    existing->xml_obj = nullptr;
    ns->_private = nullptr;
  }

  // Create a new JS wrapper via the zero-argument constructor, then attach
  // the native pointer.
  Napi::Object obj = constructor(env).New({});
  // Nothing can be constructed while a worker is being terminated.
  if (obj.IsEmpty()) {
    return obj;
  }
  XmlNamespace *wrapper = XmlNamespace::Unwrap(obj);
  wrapper->initFromNative(ns);
  return obj;
}

Napi::Value XmlNamespace::Href(const Napi::CallbackInfo& info) {
  return get_href(info.Env());
}

Napi::Value XmlNamespace::Prefix(const Napi::CallbackInfo& info) {
  return get_prefix(info.Env());
}

Napi::Value XmlNamespace::get_href(Napi::Env env) {
  if (xml_obj && xml_obj->href) {
    return Napi::String::New(env,
        reinterpret_cast<const char *>(xml_obj->href),
        xmlStrlen(xml_obj->href));
  }
  return env.Null();
}

Napi::Value XmlNamespace::get_prefix(Napi::Env env) {
  if (xml_obj && xml_obj->prefix) {
    return Napi::String::New(env,
        reinterpret_cast<const char *>(xml_obj->prefix),
        xmlStrlen(xml_obj->prefix));
  }
  return env.Null();
}

// static
void XmlNamespace::Init(Napi::Env env, Napi::Object exports) {
  Napi::Function func = DefineClass(env, "Namespace", {
    InstanceMethod("href",   &XmlNamespace::Href),
    InstanceMethod("prefix", &XmlNamespace::Prefix),
  });

  constructor(env) = Napi::Persistent(func);

  exports.Set("Namespace", func);
}

} // namespace libxmljs
