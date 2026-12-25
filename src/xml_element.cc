// Copyright 2009, Squish Tech, LLC.

#include <cstring>

#include "libxmljs.h"

#include "xml_attribute.h"
#include "xml_document.h"
#include "xml_element.h"
#include "xml_xpath_context.h"

namespace libxmljs {

// Per-env so each worker thread gets its own constructor reference.
Napi::FunctionReference &XmlElement::constructor(Napi::Env env) {
  return GetInstanceData(env)->element;
}

// doc, name, content
XmlElement::XmlElement(const Napi::CallbackInfo& info)
    : Napi::ObjectWrap<XmlElement>(info) {
  Napi::Env env = info.Env();

  // Called from C++ factory New(env, node) — will be initialized after.
  if (info.Length() == 0) {
    return;
  }

  // Called from JS: new Element(doc, name, content)
  if (info.Length() < 2 || !info[0].IsObject() || !info[1].IsString()) {
    Napi::TypeError::New(env, "Element constructor requires (doc, name[, content])")
        .ThrowAsJavaScriptException();
    return;
  }

  XmlDocument *document = UnwrapArg<XmlDocument>(info[0]);
  if (!document) {
    Napi::TypeError::New(env, "first argument must be a Document")
        .ThrowAsJavaScriptException();
    return;
  }

  std::string name = info[1].As<Napi::String>().Utf8Value();

  const char *content = nullptr;
  std::string content_str;
  if (info.Length() >= 3 && info[2].IsString()) {
    content_str = info[2].As<Napi::String>().Utf8Value();
    content = content_str.c_str();
  }

  xmlChar *encodedContent =
      content
          ? xmlEncodeSpecialChars(document->xml_obj, (const xmlChar *)content)
          : nullptr;
  xmlNode *elem = xmlNewDocNode(document->xml_obj, nullptr,
                                (const xmlChar *)name.c_str(), encodedContent);
  if (encodedContent) {
    xmlFree(encodedContent);
  }

  this->bind(this, elem);

  // Store the document reference on this JS object to prevent GC.
  info.This().As<Napi::Object>().Set("document", info[0]);

}

void XmlElement::Init(Napi::Env env, Napi::Object exports) {
  XmlNode::Define<XmlElement>(env, exports, "Element", {
    InstanceMethod("namespace", &XmlNode::Guarded<&XmlNode::Namespace>),
    InstanceMethod("name", &XmlNode::Guarded<&XmlElement::Name>),
    InstanceMethod("_attr", &XmlNode::Guarded<&XmlElement::Attr>),
    InstanceMethod("attrs", &XmlNode::Guarded<&XmlElement::Attrs>),
    InstanceMethod("find", &XmlNode::Guarded<&XmlElement::Find>),
    InstanceMethod("text", &XmlNode::Guarded<&XmlElement::Text>),
    InstanceMethod("path", &XmlNode::Guarded<&XmlElement::Path>),
    InstanceMethod("child", &XmlNode::Guarded<&XmlElement::Child>),
    InstanceMethod("childNodes", &XmlNode::Guarded<&XmlElement::ChildNodes>),
    InstanceMethod("addChild", &XmlNode::Guarded<&XmlElement::AddChild>),
    InstanceMethod("cdata", &XmlNode::Guarded<&XmlElement::AddCData>),
    InstanceMethod("nextElement", &XmlNode::Guarded<&XmlElement::NextElement>),
    InstanceMethod("prevElement", &XmlNode::Guarded<&XmlElement::PrevElement>),
    InstanceMethod("addPrevSibling", &XmlNode::Guarded<&XmlNode::AddPrevSibling>),
    InstanceMethod("addNextSibling", &XmlNode::Guarded<&XmlNode::AddNextSibling>),
    InstanceMethod("replace", &XmlNode::Guarded<&XmlNode::Replace>),
  });
}

Napi::Object XmlElement::New(Napi::Env env, xmlNode *node) {
  return XmlNode::Wrap<XmlElement>(env, node);
}

Napi::Value XmlElement::Name(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() == 0) {
    return get_name(env);
  }

  if (!is_tree_node(xml_obj)) {
    Napi::Error::New(env, "Cannot rename this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  std::string name;
  if (!ToUtf8(env, info[0], name)) {
    return env.Null();
  }
  set_name(name.c_str());
  return info.This();
}

Napi::Value XmlElement::Attr(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  std::string name;
  if (!ToUtf8(env, info[0], name)) {
    return env.Null();
  }

  // getter
  if (info.Length() == 1) {
    if (!has_element_fields(xml_obj)) {
      return env.Null();
    }
    return get_attr(env, name.c_str());
  }

  // setter
  if (!has_element_fields(xml_obj)) {
    Napi::Error::New(env, "Cannot set attributes on this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  std::string value;
  if (!ToUtf8(env, info[1], value)) {
    return env.Null();
  }
  if (!set_attr(env, name.c_str(), value.c_str())) {
    Napi::Error::New(env, "Could not set attribute")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  return info.This();
}

Napi::Value XmlElement::Attrs(const Napi::CallbackInfo& info) {
  return get_attrs(info.Env());
}

Napi::Value XmlElement::AddChild(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (!can_have_children()) {
    Napi::Error::New(env, "Cannot add nodes to this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  XmlNode *child = XmlNode::Unwrap(info[0]);
  if (!child) {
    Napi::TypeError::New(env, "argument must be an XmlNode")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  // libxml2 would half-link an attribute into anything but an element.
  if ((child->xml_obj->type == XML_ATTRIBUTE_NODE) &&
      (xml_obj->type != XML_ELEMENT_NODE)) {
    Napi::Error::New(env, "Cannot add attributes to this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  xmlNode *node = import_node(env, child->xml_obj);
  if (node == nullptr) {
    return env.Null();
  }

  const bool merges = child_will_merge(node);
  if (merges && (node == child->xml_obj)) {
    // merged child will be freed, so ensure we operate on a copy
    node = xmlCopyNode(node, 0);
  }

  node = xmlAddChild(xml_obj, node);
  if (!merges) {
    reconcile_namespaces(node);
  }
  child->ref_wrapped_ancestor();

  return info.This();
}

Napi::Value XmlElement::AddCData(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (!can_have_children()) {
    Napi::Error::New(env, "Cannot add nodes to this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  const char *content = nullptr;
  std::string content_str;
  if (info.Length() >= 1 && info[0].IsString()) {
    content_str = info[0].As<Napi::String>().Utf8Value();
    content = content_str.c_str();
  }

  xmlNode *cdata =
      xmlNewCDataBlock(xml_obj->doc, (const xmlChar *)content,
                       content ? (int)content_str.length() : 0);

  add_cdata(cdata);
  return info.This();
}

Napi::Value XmlElement::Find(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  std::string xpath_str;
  if (!ToUtf8(env, info[0], xpath_str)) {
    return env.Null();
  }

  XmlXpathContext ctxt(xml_obj);
  if (ctxt.ctxt == nullptr) {
    Napi::Error::New(env, "Could not create XPath context")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  if (info.Length() == 2) {
    if (info[1].IsString()) {
      std::string uri = info[1].As<Napi::String>().Utf8Value();
      ctxt.register_ns((const xmlChar *)"xmlns", (const xmlChar *)uri.c_str());
    } else if (info[1].IsObject()) {
      Napi::Object namespaces = info[1].As<Napi::Object>();
      Napi::Array properties = namespaces.GetPropertyNames();
      if (env.IsExceptionPending()) {
        return env.Null();
      }
      for (uint32_t i = 0; i < properties.Length(); i++) {
        Napi::Value prop_name = properties.Get(i);
        Napi::Value prop_value = namespaces.Get(prop_name);
        std::string prefix, uri;
        if (env.IsExceptionPending() || !ToUtf8(env, prop_name, prefix) ||
            !ToUtf8(env, prop_value, uri)) {
          return env.Null();
        }
        ctxt.register_ns((const xmlChar *)prefix.c_str(),
                         (const xmlChar *)uri.c_str());
      }
    }
  }

  return ctxt.evaluate(env, (const xmlChar *)xpath_str.c_str());
}

Napi::Value XmlElement::NextElement(const Napi::CallbackInfo& info) {
  return get_next_element(info.Env());
}

Napi::Value XmlElement::PrevElement(const Napi::CallbackInfo& info) {
  return get_prev_element(info.Env());
}

Napi::Value XmlElement::Text(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() == 0) {
    return get_content(env);
  }

  // An entity reference's children belong to the DTD, not to the reference.
  if (!is_tree_node(xml_obj) || (xml_obj->type == XML_ENTITY_REF_NODE)) {
    Napi::Error::New(env, "Cannot set the text of this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  std::string content;
  if (!ToUtf8(env, info[0], content)) {
    return env.Null();
  }
  set_content(content.c_str());
  return info.This();
}

Napi::Value XmlElement::Child(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() != 1 || !info[0].IsNumber()) {
    Napi::Error::New(env, "Bad argument: must provide #child() with a number")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  int32_t idx = info[0].As<Napi::Number>().Int32Value();
  return get_child(env, idx);
}

Napi::Value XmlElement::ChildNodes(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() >= 1 && info[0].IsNumber()) {
    return get_child(env, info[0].As<Napi::Number>().Int32Value());
  }

  return get_child_nodes(env);
}

Napi::Value XmlElement::Path(const Napi::CallbackInfo& info) {
  return get_path(info.Env());
}

// ---------------------------------------------------------------------------
// Private helper implementations
// ---------------------------------------------------------------------------

void XmlElement::set_name(const char *name) {
  xmlNodeSetName(xml_obj, (const xmlChar *)name);
}

Napi::Value XmlElement::get_name(Napi::Env env) {
  if (xml_obj->name) {
    return Napi::String::New(env, (const char *)xml_obj->name);
  }
  return env.Undefined();
}

// TODO(sprsquish) make these work with namespaces
Napi::Value XmlElement::get_attr(Napi::Env env, const char *name) {
  xmlAttr *attr = xmlHasProp(xml_obj, (const xmlChar *)name);
  if (attr) {
    return XmlAttribute::New(env, attr);
  }
  return env.Null();
}

// TODO(sprsquish) make these work with namespaces
bool XmlElement::set_attr(Napi::Env env, const char *name, const char *value) {
  return xmlSetProp(xml_obj, (const xmlChar *)name, (const xmlChar *)value) !=
         nullptr;
}

bool XmlElement::can_have_children() {
  return has_element_fields(xml_obj) ||
         (xml_obj->type == XML_DOCUMENT_FRAG_NODE);
}

Napi::Value XmlElement::get_attrs(Napi::Env env) {
  Napi::Array attributes = Napi::Array::New(env);
  if (!has_element_fields(xml_obj)) {
    return attributes;
  }

  xmlAttr *attr = xml_obj->properties;
  if (!attr) {
    return attributes;
  }

  uint32_t i = 0;
  do {
    attributes.Set(i++, XmlAttribute::New(env, attr));
  } while ((attr = attr->next));

  return attributes;
}

void XmlElement::add_cdata(xmlNode *cdata) {
  xmlAddChild(xml_obj, cdata);
}

Napi::Value XmlElement::get_child(Napi::Env env, int32_t idx) {
  xmlNode *child = xml_obj->children;

  int32_t i = 0;
  while (child && i < idx) {
    child = child->next;
    ++i;
  }

  if (!child) {
    return env.Null();
  }

  return XmlNode::New(env, child);
}

Napi::Value XmlElement::get_child_nodes(Napi::Env env) {
  xmlNode *child = xml_obj->children;

  if (!child) {
    return Napi::Array::New(env, 0);
  }

  uint32_t len = 0;
  do {
    ++len;
  } while ((child = child->next));

  Napi::Array children = Napi::Array::New(env, len);
  child = xml_obj->children;

  uint32_t i = 0;
  do {
    children.Set(i++, XmlNode::New(env, child));
  } while ((child = child->next) && i < len);

  return children;
}

Napi::Value XmlElement::get_path(Napi::Env env) {
  xmlChar *path = xmlGetNodePath(xml_obj);
  const char *return_path = path ? reinterpret_cast<char *>(path) : "";
  int str_len = xmlStrlen((const xmlChar *)return_path);
  Napi::String js_obj = Napi::String::New(env, return_path, str_len);
  xmlFree(path);
  return js_obj;
}

void XmlElement::unlink_children() {
  xmlNode *cur = xml_obj->children;
  while (cur != nullptr) {
    xmlNode *next = cur->next;
    if (cur->_private != nullptr) {
      static_cast<XmlNode *>(cur->_private)->remove();
    } else {
      unlink(cur);
      if (get_wrapped_descendant(cur) == nullptr) {
        xmlFreeNode(cur);
      }
    }
    cur = next;
  }
}

void XmlElement::set_content(const char *content) {
  xmlChar *encoded =
      xmlEncodeSpecialChars(xml_obj->doc, (const xmlChar *)content);
  this->unlink_children();
  xmlNodeSetContent(xml_obj, encoded);
  xmlFree(encoded);
}

Napi::Value XmlElement::get_content(Napi::Env env) {
  xmlChar *content = xmlNodeGetContent(xml_obj);
  if (content) {
    Napi::String ret_content = Napi::String::New(env, (const char *)content);
    xmlFree(content);
    return ret_content;
  }
  return Napi::String::New(env, "");
}

Napi::Value XmlElement::get_next_element(Napi::Env env) {
  xmlNode *sibling = xml_obj->next;
  if (!sibling) {
    return env.Null();
  }

  while (sibling && sibling->type != XML_ELEMENT_NODE) {
    sibling = sibling->next;
  }

  if (sibling) {
    return XmlElement::New(env, sibling);
  }

  return env.Null();
}

Napi::Value XmlElement::get_prev_element(Napi::Env env) {
  xmlNode *sibling = xml_obj->prev;
  if (!sibling) {
    return env.Null();
  }

  while (sibling && sibling->type != XML_ELEMENT_NODE) {
    sibling = sibling->prev;
  }

  if (sibling) {
    return XmlElement::New(env, sibling);
  }

  return env.Null();
}

bool XmlElement::child_will_merge(xmlNode *child) {
  return ((child->type == XML_TEXT_NODE) && (xml_obj->last != nullptr) &&
          (xml_obj->last->type == XML_TEXT_NODE) &&
          (xml_obj->last->name == child->name) && (xml_obj->last != child));
}

} // namespace libxmljs
