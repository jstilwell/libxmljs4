// Copyright 2009, Squish Tech, LLC.

#include <algorithm>
#include <string>
#include <vector>

#include <libxml/xmlsave.h>

#include "libxmljs.h"
#include "xml_attribute.h"
#include "xml_comment.h"
#include "xml_document.h"
#include "xml_element.h"
#include "xml_namespace.h"
#include "xml_node.h"
#include "xml_pi.h"
#include "xml_text.h"

namespace libxmljs {

// ---------------------------------------------------------------------------
// Wrapper setup / destructor
// ---------------------------------------------------------------------------

void XmlNode::bind(void *self, xmlNode *node) {
  self_ = self;
  LiveObjects<XmlNode>()[self] = this;

  xml_obj = node;
  xml_obj->_private = this;

  if ((xml_obj->doc != nullptr) && (xml_obj->doc->_private != nullptr)) {
    this->doc = xml_obj->doc;
    static_cast<XmlDocument *>(this->doc->_private)->Ref();
  }

  this->ref_wrapped_ancestor();
}

XmlNode::~XmlNode() {
  LiveObjects<XmlNode>().erase(self_);
  release();
}

void XmlNode::release() {
  if ((this->doc != nullptr) && (this->doc->_private != nullptr)) {
    static_cast<XmlDocument *>(this->doc->_private)->Unref();
  }
  this->doc = nullptr;
  this->unref_wrapped_ancestor();

  if (xml_obj == nullptr) {
    return;
  }

  // A newer wrapper may have taken over this node (see live_wrapper); only
  // release the back-pointer if it is still ours.
  if (xml_obj->_private == static_cast<XmlNode *>(this)) {
    xml_obj->_private = nullptr;
  }

  // Free the tree this node is in if it is not part of a document and this
  // was its last wrapper. Documents free their own DTDs.
  xmlNode *top = (xml_obj->parent == nullptr)
                     ? xml_obj
                     : get_wrapped_ancestor_or_root(xml_obj);
  if ((top->_private == nullptr) && (top->parent == nullptr) &&
      (top->type != XML_DTD_NODE) &&
      (get_wrapped_descendant(top, xml_obj) == nullptr)) {
    // Even without a parent it can have siblings.
    xmlUnlinkNode(top);
    xmlFreeNode(top);
  }
  xml_obj = nullptr;
}

// ---------------------------------------------------------------------------
// Static factory: wrap a libxml node in the correct JS subclass wrapper.
// ---------------------------------------------------------------------------

// static
XmlNode *XmlNode::live_wrapper(xmlNode *node) {
  if (node->_private == nullptr) {
    return nullptr;
  }
  XmlNode *wrapper = static_cast<XmlNode *>(node->_private);
  if (!wrapper->Value_().IsEmpty()) {
    return wrapper;
  }
  // The JS object was garbage collected but its finalizer has not run yet
  // (Node-API defers finalizers). Detach the stale wrapper so its destructor
  // leaves the node alone, and let the caller create a fresh one.
  wrapper->xml_obj = nullptr;
  node->_private = nullptr;
  return nullptr;
}

// static
Napi::Value XmlNode::New(Napi::Env env, xmlNode *node) {
  if (node == nullptr) {
    return env.Null();
  }
  switch (node->type) {
  case XML_DOCUMENT_NODE:
  case XML_HTML_DOCUMENT_NODE:
    return XmlDocument::New(env, reinterpret_cast<xmlDoc *>(node));
  case XML_NAMESPACE_DECL: {
    // XPath returns namespace nodes as temporary copies whose `next` field
    // points at the owning element. Return the declaration that is actually
    // in scope there, which lives as long as the document.
    xmlNs *copy = reinterpret_cast<xmlNs *>(node);
    xmlNode *owner = reinterpret_cast<xmlNode *>(copy->next);
    if (!has_element_fields(owner)) {
      return env.Null();
    }
    xmlNs *ns = xmlSearchNs(owner->doc, owner, copy->prefix);
    if (ns == nullptr) {
      return env.Null();
    }
    return XmlNamespace::New(env, ns);
  }
  case XML_ATTRIBUTE_NODE:
    return XmlAttribute::New(env, reinterpret_cast<xmlAttr *>(node));
  case XML_TEXT_NODE:
    return XmlText::New(env, node);
  case XML_PI_NODE:
    return XmlProcessingInstruction::New(env, node);
  case XML_COMMENT_NODE:
    return XmlComment::New(env, node);
  default:
    // Fall back to XmlElement for element nodes and anything else.
    return XmlElement::New(env, node);
  }
}

// static
XmlNode *XmlNode::Unwrap(Napi::Value value) {
  XmlNode *node = UnwrapArg<XmlNode>(value);
  return ((node != nullptr) && (node->xml_obj != nullptr)) ? node : nullptr;
}

// ---------------------------------------------------------------------------
// Static tree-walk helpers
// ---------------------------------------------------------------------------

/*
 * Return the (non-document) root, or a wrapped ancestor: whichever is closest.
 */
// static
xmlNode *XmlNode::get_wrapped_ancestor_or_root(xmlNode *xml_obj) {
  while ((xml_obj->parent != nullptr) &&
         (static_cast<void *>(xml_obj->doc) !=
          static_cast<void *>(xml_obj->parent)) &&
         (xml_obj->parent->_private == nullptr)) {
    xml_obj = xml_obj->parent;
  }
  return ((xml_obj->parent != nullptr) &&
          (static_cast<void *>(xml_obj->doc) !=
           static_cast<void *>(xml_obj->parent)))
             ? xml_obj->parent
             : xml_obj;
}

// The node after `cur` in document order within the subtree of `top`. Not
// recursive, because trees can be deeper than the stack allows.
static xmlNode *next_in_tree(xmlNode *top, xmlNode *cur) {
  // An entity reference's children belong to the DTD.
  if ((cur->children != nullptr) && (cur->type != XML_ENTITY_REF_NODE)) {
    return cur->children;
  }
  while ((cur != top) && (cur->next == nullptr)) {
    cur = cur->parent;
  }
  return (cur == top) ? nullptr : cur->next;
}

/*
 * Search the descendants of a node, and their attributes, for a JS wrapper,
 * optionally ignoring a node.
 */
// static
xmlNode *XmlNode::get_wrapped_descendant(xmlNode *top, xmlNode *skip) {
  for (xmlNode *cur = top; cur != nullptr; cur = next_in_tree(top, cur)) {
    if ((cur != top) && (cur != skip) && (cur->_private != nullptr)) {
      return cur;
    }
    if (!has_element_fields(cur)) {
      continue;
    }
    for (xmlAttr *attr = cur->properties; attr != nullptr; attr = attr->next) {
      xmlNode *node = reinterpret_cast<xmlNode *>(attr);
      if ((node != skip) && (node->_private != nullptr)) {
        return node;
      }
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// Ancestor ref-count management
// ---------------------------------------------------------------------------

xmlNode *XmlNode::get_wrapped_ancestor() {
  for (;;) {
    xmlNode *anc = get_wrapped_ancestor_or_root(xml_obj);
    if ((xml_obj == anc) || (anc->_private == nullptr)) {
      return nullptr;
    }
    // A wrapper that is already collected cannot be referenced; live_wrapper()
    // detaches it, so the next pass looks further up.
    if (live_wrapper(anc) != nullptr) {
      return anc;
    }
  }
}

void XmlNode::ref_wrapped_ancestor() {
  xmlNode *anc = this->get_wrapped_ancestor();
  if (anc == this->ancestor) {
    return;
  }
  this->unref_wrapped_ancestor();
  this->ancestor = anc;
  if (anc != nullptr) {
    static_cast<XmlNode *>(anc->_private)->Ref_();
  }
}

void XmlNode::unref_wrapped_ancestor() {
  if ((this->ancestor != nullptr) && (this->ancestor->_private != nullptr)) {
    static_cast<XmlNode *>(this->ancestor->_private)->Unref_();
  }
  this->ancestor = nullptr;
}

// ---------------------------------------------------------------------------
// Helper method implementations
// ---------------------------------------------------------------------------

Napi::Value XmlNode::get_doc(Napi::Env env) {
  return XmlDocument::New(env, xml_obj->doc);
}

// Elements and attributes are the only nodes with an `ns` field.
static bool has_ns_field(const xmlNode *node) {
  return has_element_fields(node) || (node->type == XML_ATTRIBUTE_NODE);
}

Napi::Value XmlNode::remove_namespace(Napi::Env env) {
  if (has_ns_field(xml_obj)) {
    xml_obj->ns = nullptr;
  }
  return env.Null();
}

Napi::Value XmlNode::get_namespace(Napi::Env env) {
  if (!has_ns_field(xml_obj) || !xml_obj->ns) {
    return env.Null();
  }
  return XmlNamespace::New(env, xml_obj->ns);
}

// Call visit(element, ns) for every namespace pointer in the subtree of `top`,
// which may be an attribute.
template <typename Visit>
static void for_each_namespace(xmlNode *top, Visit visit) {
  if (top->type == XML_ATTRIBUTE_NODE) {
    if (top->ns != nullptr) {
      visit(top->parent, top->ns);
    }
    return;
  }
  for (xmlNode *cur = top; cur != nullptr; cur = next_in_tree(top, cur)) {
    if (!has_element_fields(cur)) {
      continue;
    }
    if (cur->ns != nullptr) {
      visit(cur, cur->ns);
    }
    for (xmlAttr *attr = cur->properties; attr != nullptr; attr = attr->next) {
      if (attr->ns != nullptr) {
        visit(cur, attr->ns);
      }
    }
  }
}

// A copy of `ns` that lives as long as the document, in the list libxml2
// keeps for that. The list starts with the predefined `xml` namespace.
// shortcut: linear search, fine until a document sheds nodes with thousands
// of different namespaces.
static xmlNs *document_namespace(xmlDoc *doc, const xmlNs *ns) {
  xmlNs *cur = xmlSearchNs(doc, reinterpret_cast<xmlNode *>(doc),
                           reinterpret_cast<const xmlChar *>("xml"));
  if (cur == nullptr) {
    return nullptr;
  }
  for (;; cur = cur->next) {
    if (xmlStrEqual(cur->prefix, ns->prefix) &&
        xmlStrEqual(cur->href, ns->href)) {
      return cur;
    }
    if (cur->next == nullptr) {
      return cur->next = xmlNewNs(nullptr, ns->href, ns->prefix);
    }
  }
}

// The declaration of `ns` in scope at `elem`, declaring it there if needed.
static xmlNs *scoped_namespace(xmlNode *elem, xmlNs *ns) {
  const std::string base =
      ns->prefix ? reinterpret_cast<const char *>(ns->prefix) : "ns";
  std::string made_up;
  const xmlChar *prefix = ns->prefix;
  for (int i = 1;; i++) {
    xmlNs *found = xmlSearchNs(elem->doc, elem, prefix);
    if ((found != nullptr) && xmlStrEqual(found->href, ns->href)) {
      return found;
    }
    // XInclude markers cannot hold declarations.
    xmlNs *added = xmlNewNs(elem, ns->href, prefix);
    if ((added != nullptr) || (found == nullptr) ||
        (elem->type != XML_ELEMENT_NODE)) {
      return (added != nullptr) ? added : ns;
    }
    // `elem` itself binds this prefix to something else.
    made_up = base + std::to_string(i);
    prefix = reinterpret_cast<const xmlChar *>(made_up.c_str());
  }
}

static bool is_in_document(const xmlNode *node) {
  while (node->parent != nullptr) {
    node = node->parent;
  }
  return node == reinterpret_cast<const xmlNode *>(node->doc);
}

// Call before `node` is unlinked. An XInclude end marker uses the namespace
// declared on its start marker, which may now be freed first.
static void release_end_marker(xmlNode *node) {
  if (node->type != XML_XINCLUDE_START) {
    return;
  }
  for (xmlNode *cur = node->next; cur != nullptr; cur = cur->next) {
    for (xmlNs *ns = node->nsDef; ns != nullptr; ns = ns->next) {
      if ((cur->type == XML_XINCLUDE_END) && (cur->ns == ns)) {
        cur->ns = document_namespace(node->doc, ns);
      }
    }
  }
}

// Call after `node` was unlinked from `parent`. Namespaces declared on its old
// ancestors may be freed before it is, so use copies the document owns. They
// have no declaration in the subtree until reconcile_namespaces() runs.
static void detach_namespaces(xmlNode *node, const xmlNode *parent) {
  std::vector<const xmlNs *> outer;
  for (; parent != nullptr; parent = parent->parent) {
    if (has_element_fields(parent)) {
      for (xmlNs *ns = parent->nsDef; ns != nullptr; ns = ns->next) {
        outer.push_back(ns);
      }
    }
  }
  if (outer.empty()) {
    return;
  }
  for_each_namespace(node, [&](xmlNode *, xmlNs *&ns) {
    if (std::find(outer.begin(), outer.end(), ns) != outer.end()) {
      ns = document_namespace(node->doc, ns);
    }
  });
}

// static
void XmlNode::unlink(xmlNode *node) {
  const xmlNode *parent = node->parent;
  release_end_marker(node);
  xmlUnlinkNode(node);
  detach_namespaces(node, parent);
}

// static
void XmlNode::reconcile_namespaces(xmlNode *top) {
  // Only namespaces that detach_namespaces() moved to the document's list can
  // be out of scope. The first entry is `xml`, which always is in scope.
  xmlNs *moved = top->doc->oldNs ? top->doc->oldNs->next : nullptr;
  // A tree outside the document is left for when it is put into one, so that
  // building it first does not add declarations its final place already has.
  if ((moved == nullptr) || !is_in_document(top)) {
    return;
  }
  for_each_namespace(top, [&](xmlNode *elem, xmlNs *&ns) {
    for (xmlNs *cur = moved; cur != nullptr; cur = cur->next) {
      if (cur == ns) {
        ns = scoped_namespace(elem, ns);
        return;
      }
    }
  });
}

bool XmlNode::set_namespace(const xmlNs *ns) {
  if (!has_element_fields(xml_obj)) {
    return false;
  }
  xmlNs *in_scope = xmlSearchNs(xml_obj->doc, xml_obj, ns->prefix);
  if (in_scope != ns) {
    // Declared elsewhere, so it may be freed before this node is.
    in_scope = document_namespace(xml_obj->doc, ns);
    if ((in_scope != nullptr) && is_in_document(xml_obj)) {
      in_scope = scoped_namespace(xml_obj, in_scope);
    }
  }
  xml_obj->ns = in_scope;
  return in_scope != nullptr;
}

xmlNs *XmlNode::find_namespace(const char *search_str) {
  xmlNs *ns = nullptr;

  // Try prefix first.
  ns = xmlSearchNs(xml_obj->doc, xml_obj,
                   reinterpret_cast<const xmlChar *>(search_str));

  // Fall back to href.
  if (!ns) {
    ns = xmlSearchNsByHref(xml_obj->doc, xml_obj,
                           reinterpret_cast<const xmlChar *>(search_str));
  }

  return ns;
}

Napi::Value XmlNode::get_all_namespaces(Napi::Env env) {
  Napi::Array namespaces = Napi::Array::New(env);
  xmlNs **nsList = xmlGetNsList(xml_obj->doc, xml_obj);
  if (nsList != nullptr) {
    for (int i = 0; nsList[i] != nullptr; i++) {
      namespaces.Set(i, XmlNamespace::New(env, nsList[i]));
    }
    xmlFree(nsList);
  }
  return namespaces;
}

Napi::Value XmlNode::get_local_namespaces(Napi::Env env) {
  Napi::Array namespaces = Napi::Array::New(env);
  if (!has_element_fields(xml_obj)) {
    return namespaces;
  }
  xmlNs *nsDef = xml_obj->nsDef;
  for (int i = 0; nsDef; i++, nsDef = nsDef->next) {
    namespaces.Set(i, XmlNamespace::New(env, nsDef));
  }
  return namespaces;
}

Napi::Value XmlNode::get_parent(Napi::Env env) {
  if (xml_obj->parent) {
    // If the parent is actually the document node, return the document wrapper
    if (static_cast<void *>(xml_obj->parent) ==
        static_cast<void *>(xml_obj->doc)) {
      return XmlDocument::New(env, xml_obj->doc);
    }
    return XmlNode::New(env, xml_obj->parent);
  }
  if (xml_obj->doc == nullptr) {
    return env.Null();
  }
  return XmlDocument::New(env, xml_obj->doc);
}

Napi::Value XmlNode::get_prev_sibling(Napi::Env env) {
  if (xml_obj->prev) {
    return XmlNode::New(env, xml_obj->prev);
  }
  return env.Null();
}

Napi::Value XmlNode::get_next_sibling(Napi::Env env) {
  if (xml_obj->next) {
    return XmlNode::New(env, xml_obj->next);
  }
  return env.Null();
}

Napi::Value XmlNode::get_line_number(Napi::Env env) {
  return Napi::Number::New(env, static_cast<double>(xmlGetLineNo(xml_obj)));
}

Napi::Value XmlNode::clone(Napi::Env env, bool recurse) {
  if (!is_tree_node(xml_obj) && (xml_obj->type != XML_ATTRIBUTE_NODE)) {
    Napi::Error::New(env, "This node type cannot be cloned")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  xmlNode *new_xml_obj = xmlDocCopyNode(xml_obj, xml_obj->doc, recurse ? 1 : 0);
  if (new_xml_obj == nullptr) {
    Napi::Error::New(env, "Could not clone node").ThrowAsJavaScriptException();
    return env.Null();
  }
  return XmlNode::New(env, new_xml_obj);
}

Napi::Value XmlNode::to_string(Napi::Env env, int options) {
  xmlBuffer *buf = xmlBufferCreate();
  if (buf == nullptr) {
    return env.Null();
  }
  const char *enc = "UTF-8";

  xmlSaveCtxt *savectx = xmlSaveToBuffer(buf, enc, options);
  if (savectx == nullptr) {
    xmlBufferFree(buf);
    return env.Null();
  }
  xmlSaveTree(savectx, xml_obj);
  xmlSaveFlush(savectx);

  const xmlChar *xmlstr = xmlBufferContent(buf);

  if (xmlstr) {
    Napi::String str = Napi::String::New(
        env, reinterpret_cast<const char *>(xmlstr), xmlBufferLength(buf));
    xmlSaveClose(savectx);
    xmlBufferFree(buf);
    return str;
  }

  xmlSaveClose(savectx);
  xmlBufferFree(buf);
  return env.Null();
}

bool XmlNode::remove() {
  // DTDs and declarations are owned by their document's hash tables, not
  // by the tree; unlinking one would leave it to be freed with the wrong
  // deallocator.
  if (!is_tree_node(xml_obj) && (xml_obj->type != XML_ATTRIBUTE_NODE)) {
    return false;
  }
  this->unref_wrapped_ancestor();
  unlink(xml_obj);
  return true;
}

xmlNode *XmlNode::import_node(Napi::Env env, xmlNode *node) {
  if (!is_tree_node(node) && (node->type != XML_ATTRIBUTE_NODE)) {
    Napi::Error::New(env, "This node type cannot be moved or copied")
        .ThrowAsJavaScriptException();
    return nullptr;
  }
  // Refuse to make the tree circular. A childless node cannot contain this
  // one. An entity's content could, through a reference to that entity.
  for (xmlNode *cur = xml_obj; cur != nullptr;
       cur = node->children ? cur->parent : nullptr) {
    if ((cur == node) || (cur->type == XML_ENTITY_DECL)) {
      Napi::Error::New(env, "Cannot put a node inside itself")
          .ThrowAsJavaScriptException();
      return nullptr;
    }
  }
  if (xml_obj->doc == node->doc) {
    static_cast<XmlNode *>(node->_private)->remove();
    return node;
  }
  xmlNode *copy = xmlDocCopyNode(node, xml_obj->doc, 1);
  if (copy == nullptr) {
    Napi::Error::New(env, "Failed to copy node to new Document.")
        .ThrowAsJavaScriptException();
  }
  return copy;
}

Napi::Value XmlNode::get_type(Napi::Env env) {
  switch (xml_obj->type) {
  case XML_ELEMENT_NODE:        return Napi::String::New(env, "element");
  case XML_ATTRIBUTE_NODE:      return Napi::String::New(env, "attribute");
  case XML_TEXT_NODE:           return Napi::String::New(env, "text");
  case XML_CDATA_SECTION_NODE:  return Napi::String::New(env, "cdata");
  case XML_ENTITY_REF_NODE:     return Napi::String::New(env, "entity_ref");
  case XML_ENTITY_NODE:         return Napi::String::New(env, "entity");
  case XML_PI_NODE:             return Napi::String::New(env, "pi");
  case XML_COMMENT_NODE:        return Napi::String::New(env, "comment");
  case XML_DOCUMENT_NODE:       return Napi::String::New(env, "document");
  case XML_DOCUMENT_TYPE_NODE:  return Napi::String::New(env, "document_type");
  case XML_DOCUMENT_FRAG_NODE:  return Napi::String::New(env, "document_frag");
  case XML_NOTATION_NODE:       return Napi::String::New(env, "notation");
  case XML_HTML_DOCUMENT_NODE:  return Napi::String::New(env, "html_document");
  case XML_DTD_NODE:            return Napi::String::New(env, "dtd");
  case XML_ELEMENT_DECL:        return Napi::String::New(env, "element_decl");
  case XML_ATTRIBUTE_DECL:      return Napi::String::New(env, "attribute_decl");
  case XML_ENTITY_DECL:         return Napi::String::New(env, "entity_decl");
  case XML_NAMESPACE_DECL:      return Napi::String::New(env, "namespace_decl");
  case XML_XINCLUDE_START:      return Napi::String::New(env, "xinclude_start");
  case XML_XINCLUDE_END:        return Napi::String::New(env, "xinclude_end");
  case XML_DOCB_DOCUMENT_NODE:  return Napi::String::New(env, "docb_document");
  }
  return env.Null();
}

// ---------------------------------------------------------------------------
// Prototype method wrappers — called by subclass instance method delegates.
// Each subclass registers these as InstanceMethods by wrapping with a lambda
// or a concrete method that calls the corresponding XmlNode method.
// ---------------------------------------------------------------------------

Napi::Value XmlNode::Doc(const Napi::CallbackInfo& info) {
  return get_doc(info.Env());
}

Napi::Value XmlNode::Namespace(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  // namespace() — get the node's current namespace
  if (info.Length() == 0) {
    return get_namespace(env);
  }

  // namespace(null) — remove the namespace
  if (info[0].IsNull()) {
    return remove_namespace(env);
  }

  const xmlNs *ns = nullptr;

  // namespace(nsObj) — an XmlNamespace JS object was provided
  if (XmlNamespace *given = UnwrapArg<XmlNamespace>(info[0])) {
    ns = given->xml_obj;
  }

  // namespace(href) or namespace(prefix, href) — search existing namespaces
  if (info[0].IsString()) {
    ns = find_namespace(info[0].As<Napi::String>().Utf8Value().c_str());
  }

  // Namespace not found — create a new one attached to this node.
  if (ns == nullptr) {
    // The href is the last argument in both the one- and two-argument forms.
    // XmlNamespace's constructor requires it to be a string; reject anything
    // else here so the caller gets a useful message naming the argument,
    // rather than the constructor's generic one.
    Napi::Value href = info.Length() == 1 ? info[0] : info[1];
    if (!href.IsString()) {
      Napi::TypeError::New(env, "namespace href must be a string")
          .ThrowAsJavaScriptException();
      return env.Null();
    }
    Napi::Value prefix = info.Length() == 1 ? env.Null() : info[0];

    // A throwing constructor returns with a JS exception pending.
    XmlNamespace *created = UnwrapArg<XmlNamespace>(
        XmlNamespace::constructor(env).New({Value_(), prefix, href}));
    if (env.IsExceptionPending() || (created == nullptr)) {
      return env.Null();
    }
    ns = created->xml_obj;
  }

  if (!set_namespace(ns)) {
    Napi::Error::New(env, "Cannot set a namespace on this node")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  return Value_();
}

Napi::Value XmlNode::Namespaces(const Napi::CallbackInfo& info) {
  // Treat only a literal `true` as requesting local-only namespaces.
  if ((info.Length() == 0) || !info[0].IsBoolean() ||
      !info[0].As<Napi::Boolean>().Value()) {
    return get_all_namespaces(info.Env());
  }
  return get_local_namespaces(info.Env());
}

Napi::Value XmlNode::Parent(const Napi::CallbackInfo& info) {
  return get_parent(info.Env());
}

Napi::Value XmlNode::PrevSibling(const Napi::CallbackInfo& info) {
  return get_prev_sibling(info.Env());
}

Napi::Value XmlNode::NextSibling(const Napi::CallbackInfo& info) {
  return get_next_sibling(info.Env());
}

Napi::Value XmlNode::LineNumber(const Napi::CallbackInfo& info) {
  return get_line_number(info.Env());
}

Napi::Value XmlNode::Type(const Napi::CallbackInfo& info) {
  return get_type(info.Env());
}

bool ReadSaveOptions(Napi::Object obj, int &options) {
  auto is = [&](const char *name, bool expected) {
    Napi::Value value = obj.Get(name);
    return value.IsBoolean() && (value.As<Napi::Boolean>().Value() == expected);
  };

  // drop the XML declaration
  if (is("declaration", false)) {
    options |= XML_SAVE_NO_DECL;
  }
  if (is("format", true)) {
    options |= XML_SAVE_FORMAT;
  }
  // no empty tags (only XML): <title></title> instead of <title/>
  if (is("selfCloseEmpty", false)) {
    options |= XML_SAVE_NO_EMPTY;
  }
  // format with non-significant whitespace
  if (is("whitespace", true)) {
    options |= XML_SAVE_WSNONSIG;
  }

  Napi::Value typeVal = obj.Get("type");
  if (typeVal.IsString()) {
    std::string type = typeVal.As<Napi::String>().Utf8Value();
    if (type == "XML" || type == "xml") {
      options |= XML_SAVE_AS_XML; // force XML serialization on HTML doc
    } else if (type == "HTML" || type == "html") {
      options |= XML_SAVE_AS_HTML; // force HTML serialization on XML doc
      // The HTML serializer only formats HTML documents' nodes, so formatted
      // output of an XML document has to use the XHTML one.
      if (options & XML_SAVE_FORMAT) {
        options |= XML_SAVE_XHTML;
      }
    } else if (type == "XHTML" || type == "xhtml") {
      options |= XML_SAVE_XHTML; // force XHTML serialization
    }
  }
  return !obj.Env().IsExceptionPending();
}

Napi::Value XmlNode::ToString(const Napi::CallbackInfo& info) {
  int options = 0;
  if (info[0].IsBoolean()) {
    if (info[0].As<Napi::Boolean>().Value()) {
      options |= XML_SAVE_FORMAT;
    }
  } else if (info[0].IsObject() &&
             !ReadSaveOptions(info[0].As<Napi::Object>(), options)) {
    return info.Env().Null();
  }
  return to_string(info.Env(), options);
}

Napi::Value XmlNode::Remove(const Napi::CallbackInfo& info) {
  if (!remove()) {
    Napi::Error::New(info.Env(), "This node type cannot be removed")
        .ThrowAsJavaScriptException();
    return info.Env().Null();
  }
  return Value_();
}

Napi::Value XmlNode::Clone(const Napi::CallbackInfo& info) {
  bool recurse = true;
  if (info.Length() == 1 && info[0].IsBoolean()) {
    recurse = info[0].As<Napi::Boolean>().Value();
  }
  return clone(info.Env(), recurse);
}

// libxml2 merges adjacent text nodes when inserting a sibling and frees the
// inserted node. Mirror its rules so add_sibling() can insert a copy instead
// and keep the caller's JS text node valid.
static bool sibling_will_merge(xmlNode *cur, xmlNode *elem, bool prev) {
  if (elem->type != XML_TEXT_NODE) {
    return false;
  }
  if (cur->type == XML_TEXT_NODE) {
    return true;
  }
  xmlNode *neighbour = prev ? cur->prev : cur->next;
  return (neighbour != nullptr) && (neighbour->type == XML_TEXT_NODE) &&
         (neighbour->name == cur->name);
}

Napi::Value XmlNode::add_sibling(const Napi::CallbackInfo& info, bool prev) {
  Napi::Env env = info.Env();

  if (!is_tree_node(xml_obj)) {
    Napi::Error::New(env, "Cannot add nodes to this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  XmlNode *sibling = Unwrap(info[0]);
  if ((sibling == nullptr) || (sibling->xml_obj->type == XML_ATTRIBUTE_NODE)) {
    Napi::TypeError::New(env, "argument must be an XmlNode")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  if (sibling == this) {
    return info[0];
  }

  xmlNode *node = import_node(env, sibling->xml_obj);
  if (node == nullptr) {
    return env.Null();
  }
  const bool copied = node != sibling->xml_obj;
  const bool merges = sibling_will_merge(xml_obj, node, prev);
  if (merges && !copied) {
    // merged sibling will be freed, so ensure we operate on a copy
    node = xmlCopyNode(node, 0);
  }

  node = prev ? xmlAddPrevSibling(xml_obj, node)
              : xmlAddNextSibling(xml_obj, node);
  if (!merges) {
    reconcile_namespaces(node);
  }
  if (copied) {
    return New(env, node);
  }
  sibling->ref_wrapped_ancestor();
  return info[0];
}

Napi::Value XmlNode::AddPrevSibling(const Napi::CallbackInfo& info) {
  return add_sibling(info, true);
}

Napi::Value XmlNode::AddNextSibling(const Napi::CallbackInfo& info) {
  return add_sibling(info, false);
}

Napi::Value XmlNode::Replace(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (!is_tree_node(xml_obj)) {
    Napi::Error::New(env, "Cannot replace this node type")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  XmlNode *other = Unwrap(info[0]);
  if (!info[0].IsString() &&
      ((other == nullptr) || (other->xml_obj->type == XML_ATTRIBUTE_NODE))) {
    Napi::TypeError::New(env, "argument must be a string or XmlNode")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  // A node without a parent has no place to give to the replacement.
  if ((other == this) || (xml_obj->parent == nullptr)) {
    return info[0];
  }

  xmlNode *node;
  if (other == nullptr) {
    std::string content = info[0].As<Napi::String>().Utf8Value();
    node = xmlNewDocText(xml_obj->doc,
                         reinterpret_cast<const xmlChar *>(content.c_str()));
  } else {
    node = import_node(env, other->xml_obj);
  }
  if (node == nullptr) {
    return env.Null();
  }

  const xmlNode *parent = xml_obj->parent;
  this->unref_wrapped_ancestor();
  release_end_marker(xml_obj);
  xmlReplaceNode(xml_obj, node);
  detach_namespaces(xml_obj, parent);
  reconcile_namespaces(node);

  if (other == nullptr) {
    return info[0];
  }
  if (node != other->xml_obj) {
    return New(env, node);
  }
  other->ref_wrapped_ancestor();
  return info[0];
}

} // namespace libxmljs
