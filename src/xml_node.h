// Copyright 2009, Squish Tech, LLC.
#ifndef SRC_XML_NODE_H_
#define SRC_XML_NODE_H_

#include <string>
#include <vector>

#include <napi.h>
#include <libxml/tree.h>

#include "libxmljs.h"

namespace libxmljs {

// True for node types whose C struct is a full xmlNode, so the
// element-specific fields (ns, content, properties, nsDef) exist and may be
// read. DTDs, declarations, attributes, namespaces and documents use
// different structs and must never be treated as elements.
inline bool has_element_fields(const xmlNode *node) {
  return (node != nullptr) &&
         ((node->type == XML_ELEMENT_NODE) ||
          (node->type == XML_XINCLUDE_START) ||
          (node->type == XML_XINCLUDE_END));
}

// True for node types that are plain tree nodes (xmlNode struct) and can
// safely be linked, unlinked, or have children added via the tree API.
inline bool is_tree_node(const xmlNode *node) {
  if (node == nullptr) {
    return false;
  }
  switch (node->type) {
  case XML_ELEMENT_NODE:
  case XML_TEXT_NODE:
  case XML_CDATA_SECTION_NODE:
  case XML_ENTITY_REF_NODE:
  case XML_PI_NODE:
  case XML_COMMENT_NODE:
  case XML_DOCUMENT_FRAG_NODE:
  case XML_XINCLUDE_START:
  case XML_XINCLUDE_END:
    return true;
  default:
    return false;
  }
}

// Convert a JS value to a UTF-8 string the way libxmljs2's Nan::Utf8String
// did (String(value)), so numbers and booleans keep working. Returns false
// with a JS exception pending if the conversion throws (e.g. a Symbol).
inline bool ToUtf8(Napi::Env env, Napi::Value value, std::string &out) {
  Napi::String str = value.ToString();
  if (env.IsExceptionPending()) {
    return false;
  }
  out = str.Utf8Value();
  return true;
}

// Add the xmlSaveOption flags that a toString() options object asks for.
// Returns false with a JS exception pending if reading one threw.
bool ReadSaveOptions(Napi::Object obj, int &options);

// The class a node method belongs to.
template <typename T> struct MethodClass;
template <typename T>
struct MethodClass<Napi::Value (T::*)(const Napi::CallbackInfo &)> {
  using type = T;
};

// XmlNode is a plain C++ base class (NOT an ObjectWrap itself).
// Each concrete subclass (XmlElement, XmlText, XmlComment, etc.) inherits
// from BOTH Napi::ObjectWrap<ConcreteType> AND XmlNode.
//
// This avoids the CRTP collision that would result from trying to have
// XmlNode : Napi::ObjectWrap<XmlNode> with XmlElement : XmlNode, because
// node-addon-api does not support inheriting ObjectWrap through a hierarchy.
class XmlNode {
public:
  // Null once libxml2 has freed the node.
  xmlNode *xml_obj = nullptr;

  // Closest wrapped ancestor in the libxml tree (used for ref-counting).
  xmlNode *ancestor = nullptr;

  // The libxml document this node belongs to.
  xmlDoc *doc = nullptr;

  virtual ~XmlNode();

  // True once the JS object is gone, which can be long before the destructor
  // runs. release() then does the destructor's work early.
  bool is_collected() { return Value_().IsEmpty(); }
  void release();

  // Make this the wrapper of `node`. `self` is the pointer that
  // napi_unwrap() returns for the wrapper's JS object.
  void bind(void *self, xmlNode *node);

  // Ancestor reference management — keeps the ancestor's JS wrapper alive.
  void ref_wrapped_ancestor();
  void unref_wrapped_ancestor();
  xmlNode *get_wrapped_ancestor();

  // Internal tree-walk helpers used by the destructor and ref management.
  // Exposed as static members so subclass .cc files can use them if needed.
  static xmlNode *get_wrapped_ancestor_or_root(xmlNode *node);
  static xmlNode *get_wrapped_descendant(xmlNode *node,
                                         xmlNode *skip = nullptr);

  // Unlink `node` so that it stays valid without its old ancestors.
  static void unlink(xmlNode *node);

  // Point the namespaces of a subtree that was just linked in at
  // declarations in scope there, adding the ones that are missing.
  static void reconcile_namespaces(xmlNode *top);

  // Pure virtual interface that each concrete ObjectWrap subclass implements.
  // Value_() returns the JS object for this wrapper.
  // Ref_() / Unref_() delegate to Napi::ObjectWrap<T>::Ref/Unref.
  virtual Napi::Object Value_() = 0;
  virtual void Ref_() = 0;
  virtual void Unref_() = 0;

  // Factory: create the correct concrete wrapper (XmlElement, XmlText, etc.)
  // for the given libxml node.
  static Napi::Value New(Napi::Env env, xmlNode *node);

  // Return the node's existing wrapper if its JS object is still alive.
  // A wrapper whose JS object was collected but not yet finalized is
  // detached and nullptr is returned, so callers create a fresh one.
  static XmlNode *live_wrapper(xmlNode *node);

  // The JS object for `node`: its live wrapper's, or a new T's.
  template <typename T>
  static Napi::Object Wrap(Napi::Env env, xmlNode *node) {
    if (XmlNode *existing = live_wrapper(node)) {
      return existing->Value_();
    }
    T *wrapper;
    Napi::Object obj = Construct(env, wrapper);
    if (wrapper != nullptr) {
      wrapper->bind(wrapper, node);
    }
    return obj;
  }

  // The node behind a JS argument, or nullptr if it is not a node or
  // libxml2 has freed it.
  static XmlNode *Unwrap(Napi::Value value);

  // An instance method that throws once libxml2 has freed the node.
  template <auto Method>
  Napi::Value Guarded(const Napi::CallbackInfo &info) {
    if (xml_obj == nullptr) {
      Napi::Error::New(info.Env(), "This node no longer exists")
          .ThrowAsJavaScriptException();
      return info.Env().Undefined();
    }
    using T = typename MethodClass<decltype(Method)>::type;
    return (static_cast<T *>(this)->*Method)(info);
  }

  // Define the JS class T: the methods every node has, plus its own.
  template <typename T>
  static void Define(Napi::Env env, Napi::Object exports, const char *name,
                     std::vector<Napi::ClassPropertyDescriptor<T>> methods) {
    methods.insert(
        methods.end(),
        {
            T::InstanceMethod("doc", &XmlNode::Guarded<&XmlNode::Doc>),
            T::InstanceMethod("parent", &XmlNode::Guarded<&XmlNode::Parent>),
            T::InstanceMethod("namespaces",
                              &XmlNode::Guarded<&XmlNode::Namespaces>),
            T::InstanceMethod("prevSibling",
                              &XmlNode::Guarded<&XmlNode::PrevSibling>),
            T::InstanceMethod("nextSibling",
                              &XmlNode::Guarded<&XmlNode::NextSibling>),
            T::InstanceMethod("line", &XmlNode::Guarded<&XmlNode::LineNumber>),
            T::InstanceMethod("type", &XmlNode::Guarded<&XmlNode::Type>),
            T::InstanceMethod("remove", &XmlNode::Guarded<&XmlNode::Remove>),
            T::InstanceMethod("clone", &XmlNode::Guarded<&XmlNode::Clone>),
            T::InstanceMethod("toString",
                              &XmlNode::Guarded<&XmlNode::ToString>),
        });
    Napi::Function func = T::DefineClass(env, name, methods);
    T::constructor(env) = Napi::Persistent(func);
    exports.Set(name, func);
  }

  // -----------------------------------------------------------------------
  // Helper methods (pure C++ logic, called by the Method_ wrappers below).
  // -----------------------------------------------------------------------
  Napi::Value get_doc(Napi::Env env);
  Napi::Value remove_namespace(Napi::Env env);
  Napi::Value get_namespace(Napi::Env env);
  // Returns false if this node type cannot carry a namespace.
  bool set_namespace(const xmlNs *ns);
  xmlNs *find_namespace(const char *search_str);
  Napi::Value get_all_namespaces(Napi::Env env);
  Napi::Value get_local_namespaces(Napi::Env env);
  Napi::Value get_parent(Napi::Env env);
  Napi::Value get_prev_sibling(Napi::Env env);
  Napi::Value get_next_sibling(Napi::Env env);
  Napi::Value get_line_number(Napi::Env env);
  Napi::Value clone(Napi::Env env, bool recurse);
  Napi::Value get_type(Napi::Env env);
  Napi::Value to_string(Napi::Env env, int options = 0);
  // Returns false if this node type cannot be unlinked from its parent.
  bool remove();
  // Get `node` ready to be linked in next to or below this one: unlink it,
  // or copy it if it is from another document. Returns nullptr with a JS
  // exception pending if it cannot go there.
  xmlNode *import_node(Napi::Env env, xmlNode *node);

  // -----------------------------------------------------------------------
  // Prototype methods. Define() registers the ones every node class has; the
  // rest are listed by the classes that have them.
  // -----------------------------------------------------------------------
  Napi::Value Doc(const Napi::CallbackInfo& info);
  Napi::Value Namespace(const Napi::CallbackInfo& info);
  Napi::Value Namespaces(const Napi::CallbackInfo& info);
  Napi::Value Parent(const Napi::CallbackInfo& info);
  Napi::Value PrevSibling(const Napi::CallbackInfo& info);
  Napi::Value NextSibling(const Napi::CallbackInfo& info);
  Napi::Value LineNumber(const Napi::CallbackInfo& info);
  Napi::Value Type(const Napi::CallbackInfo& info);
  Napi::Value ToString(const Napi::CallbackInfo& info);
  Napi::Value Remove(const Napi::CallbackInfo& info);
  Napi::Value Clone(const Napi::CallbackInfo& info);
  Napi::Value AddPrevSibling(const Napi::CallbackInfo& info);
  Napi::Value AddNextSibling(const Napi::CallbackInfo& info);
  Napi::Value Replace(const Napi::CallbackInfo& info);

private:
  Napi::Value add_sibling(const Napi::CallbackInfo& info, bool prev);

  void *self_ = nullptr;
};

} // namespace libxmljs

#endif // SRC_XML_NODE_H_
