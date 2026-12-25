// Copyright 2009, Squish Tech, LLC.

#include "xml_attribute.h"
#include "xml_document.h"
#include "xml_element.h"
#include "xml_namespace.h"

#include "libxmljs.h"

#include <libxml/valid.h>

namespace libxmljs {

// Per-env so each worker thread gets its own constructor reference.
Napi::FunctionReference &XmlAttribute::constructor(Napi::Env env) {
  return GetInstanceData(env)->attribute;
}

XmlAttribute::XmlAttribute(const Napi::CallbackInfo& info)
    : Napi::ObjectWrap<XmlAttribute>(info) {
  // Zero-argument form: called from C++ factory. Caller sets xml_obj directly.
  if (info.Length() == 0) return;

  // JS-land construction not supported for attributes.
  Napi::Error::New(info.Env(), "XmlAttribute cannot be constructed from JS directly")
      .ThrowAsJavaScriptException();
}

// static
Napi::Value XmlAttribute::New(Napi::Env env, xmlAttr *attr) {
  // xmlHasProp can return a DTD attribute declaration (a different struct)
  // for defaulted attributes; only real attribute nodes are wrapped.
  if ((attr == nullptr) || (attr->type != XML_ATTRIBUTE_NODE)) {
    return env.Null();
  }

  return XmlNode::Wrap<XmlAttribute>(env, reinterpret_cast<xmlNode *>(attr));
}

Napi::Value XmlAttribute::Name(const Napi::CallbackInfo& info) {
  return get_name(info.Env());
}

Napi::Value XmlAttribute::GetValue(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  // attr.value('new value')
  if (info.Length() > 0) {
    std::string val;
    if (!ToUtf8(env, info[0], val)) {
      return env.Null();
    }
    set_value(val.c_str());
    return Value_();
  }

  // attr.value()
  return get_value(env);
}

Napi::Value XmlAttribute::Node(const Napi::CallbackInfo& info) {
  return get_element(info.Env());
}

Napi::Value XmlAttribute::GetNamespace(const Napi::CallbackInfo& info) {
  return get_attr_namespace(info.Env());
}

Napi::Value XmlAttribute::get_name(Napi::Env env) {
  if (xml_obj->name) {
    return Napi::String::New(env,
        reinterpret_cast<const char *>(xml_obj->name),
        xmlStrlen(xml_obj->name));
  }
  return env.Null();
}

Napi::Value XmlAttribute::get_value(Napi::Env env) {
  xmlChar *value = xmlNodeGetContent(xml_obj);
  if (value != nullptr) {
    Napi::String ret = Napi::String::New(env,
        reinterpret_cast<const char *>(value),
        xmlStrlen(value));
    xmlFree(value);
    return ret;
  }
  return env.Null();
}

void XmlAttribute::set_value(const char *value) {
  xmlAttr *attr = reinterpret_cast<xmlAttr *>(xml_obj);

  // The document's ID table looks attributes up by their current value.
  const bool is_id = attr->atype == XML_ATTRIBUTE_ID;
  if (is_id)
    xmlRemoveID(attr->doc, attr);

  if (attr->children)
    xmlFreeNodeList(attr->children);

  attr->children = attr->last = nullptr;

  if (value) {
    xmlChar *buffer;
    xmlNode *tmp;

    // Encode our content
    buffer = xmlEncodeEntitiesReentrant(attr->doc, (const xmlChar *)value);

    attr->children = xmlStringGetNodeList(attr->doc, buffer);
    attr->last = nullptr;
    tmp = attr->children;

    // Loop through the children
    for (tmp = attr->children; tmp; tmp = tmp->next) {
      tmp->parent = reinterpret_cast<xmlNode *>(attr);
      tmp->doc = attr->doc;
      if (tmp->next == nullptr)
        attr->last = tmp;
    }

    // Free up memory
    xmlFree(buffer);

    if (is_id)
      xmlAddID(nullptr, attr->doc, (const xmlChar *)value, attr);
  }
}

Napi::Value XmlAttribute::get_element(Napi::Env env) {
  xmlAttr *attr = reinterpret_cast<xmlAttr *>(xml_obj);
  if (attr->parent == nullptr) {
    return env.Null();
  }
  return XmlNode::New(env, attr->parent);
}

Napi::Value XmlAttribute::get_attr_namespace(Napi::Env env) {
  xmlAttr *attr = reinterpret_cast<xmlAttr *>(xml_obj);
  if (!attr->ns) {
    return env.Null();
  }
  return XmlNamespace::New(env, attr->ns);
}

// static
void XmlAttribute::Init(Napi::Env env, Napi::Object exports) {
  XmlNode::Define<XmlAttribute>(env, exports, "Attribute", {
    InstanceMethod("namespace", &XmlNode::Guarded<&XmlAttribute::GetNamespace>),
    InstanceMethod("name", &XmlNode::Guarded<&XmlAttribute::Name>),
    InstanceMethod("value", &XmlNode::Guarded<&XmlAttribute::GetValue>),
    InstanceMethod("node", &XmlNode::Guarded<&XmlAttribute::Node>),
  });
}

} // namespace libxmljs
