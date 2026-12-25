// Copyright 2009, Squish Tech, LLC.

#include <node.h>
#include <node_buffer.h>

#include <climits>
#include <cstring>

//#include <libxml/tree.h>
#include <libxml/HTMLparser.h>
#include <libxml/HTMLtree.h>
#include <libxml/relaxng.h>
#include <libxml/schematron.h>
#include <libxml/xinclude.h>
#include <libxml/xmlsave.h>
#include <libxml/xmlschemas.h>

#include "xml_attribute.h"
#include "xml_comment.h"
#include "xml_document.h"
#include "xml_element.h"
#include "xml_namespace.h"
#include "xml_node.h"
#include "xml_pi.h"
#include "xml_syntax_error.h"
#include "xml_text.h"

#include "libxmljs.h"

namespace libxmljs {

// Per-env so each worker thread gets its own constructor reference.
Napi::FunctionReference &XmlDocument::constructor(Napi::Env env) {
  return GetInstanceData(env)->document;
}

Napi::Value XmlDocument::Encoding(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  // if no args, get the encoding
  if (info.Length() == 0 || info[0].IsUndefined()) {
    if (xml_obj->encoding)
      return Napi::String::New(
          env,
          (const char *)xml_obj->encoding,
          xmlStrlen((const xmlChar *)xml_obj->encoding));

    return env.Null();
  }

  // set the encoding otherwise
  std::string encoding;
  if (!ToUtf8(env, info[0], encoding)) {
    return env.Null();
  }
  setEncoding(encoding.c_str());
  return info.This();
}

void XmlDocument::setEncoding(const char *encoding) {
  if (xml_obj->encoding != NULL) {
    xmlFree((xmlChar *)xml_obj->encoding);
  }

  xml_obj->encoding = xmlStrdup((const xmlChar *)encoding);
}

Napi::Value XmlDocument::Version(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (xml_obj->version)
    return Napi::String::New(
        env,
        (const char *)xml_obj->version,
        xmlStrlen((const xmlChar *)xml_obj->version));

  return env.Null();
}

Napi::Value XmlDocument::Root(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  xmlNode *root = xmlDocGetRootElement(xml_obj);

  if (info.Length() == 0 || info[0].IsUndefined()) {
    if (!root) {
      return env.Null();
    }
    return XmlNode::New(env, root);
  }

  if (root != NULL) {
    Napi::Error::New(env, "Holder document already has a root node")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  // set the element as the root element for the document
  // allows for proper retrieval of root later
  XmlNode *node = XmlNode::Unwrap(info[0]);
  if ((node == nullptr) || !is_tree_node(node->xml_obj)) {
    Napi::TypeError::New(env, "root must be a node")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  // libxml2 would merge the second text node into the first and free it.
  if ((node->xml_obj->type == XML_TEXT_NODE) && (xml_obj->last != nullptr) &&
      (xml_obj->last->type == XML_TEXT_NODE)) {
    Napi::Error::New(env, "Document already contains text")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  if (node->xml_obj->doc != xml_obj) {
    xmlNode *copy = xmlDocCopyNode(node->xml_obj, xml_obj, 1);
    if (copy == nullptr) {
      Napi::Error::New(env, "Failed to copy node to new Document.")
          .ThrowAsJavaScriptException();
      return env.Null();
    }
    xmlDocSetRootElement(xml_obj, copy);
    return XmlNode::New(env, copy);
  }

  node->remove();
  xmlDocSetRootElement(xml_obj, node->xml_obj);
  XmlNode::reconcile_namespaces(node->xml_obj);
  return info[0];
}

Napi::Value XmlDocument::GetDtd(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  xmlDtdPtr dtd = xmlGetIntSubset(xml_obj);

  if (!dtd) {
    return env.Null();
  }

  const char *name = (const char *)dtd->name;
  const char *extId = (const char *)dtd->ExternalID;
  const char *sysId = (const char *)dtd->SystemID;

  Napi::Object dtdObj = Napi::Object::New(env);
  Napi::Value nameValue = env.Null();
  Napi::Value extValue = env.Null();
  Napi::Value sysValue = env.Null();

  if (name != NULL) {
    nameValue = Napi::String::New(env, name, strlen(name));
  }

  if (extId != NULL) {
    extValue = Napi::String::New(env, extId, strlen(extId));
  }

  if (sysId != NULL) {
    sysValue = Napi::String::New(env, sysId, strlen(sysId));
  }

  dtdObj.Set("name", nameValue);
  dtdObj.Set("externalId", extValue);
  dtdObj.Set("systemId", sysValue);

  return dtdObj;
}

Napi::Value XmlDocument::SetDtd(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  std::string name;
  if (!ToUtf8(env, info[0], name)) {
    return env.Null();
  }

  // must be set to null in order for xmlCreateIntSubset to ignore them
  const char *extId = NULL;
  const char *sysId = NULL;
  std::string extIdStr, sysIdStr;

  if (info.Length() > 1 && info[1].IsString()) {
    extIdStr = info[1].As<Napi::String>().Utf8Value();
    if (!extIdStr.empty()) {
      extId = extIdStr.c_str();
    }
  }

  if (info.Length() > 2 && info[2].IsString()) {
    sysIdStr = info[2].As<Napi::String>().Utf8Value();
    if (!sysIdStr.empty()) {
      sysId = sysIdStr.c_str();
    }
  }

  // No good way of unsetting the doctype if it is previously set...this allows
  // us to.
  xmlDtdPtr dtd = xmlGetIntSubset(xml_obj);

  if (dtd != NULL) {
    xmlUnlinkNode((xmlNodePtr)dtd);
    if ((dtd->children == NULL) && (dtd->_private == NULL)) {
      xmlFreeDtd(dtd);
    } else {
      retired_dtds.push_back(dtd);
    }
  }

  xmlCreateIntSubset(xml_obj, (const xmlChar *)name.c_str(),
                     (const xmlChar *)extId, (const xmlChar *)sysId);

  return info.This();
}

Napi::Value XmlDocument::ToString(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  int options = 0;
  const char *encoding = "UTF-8";
  std::string encodingStr;

  if (info.Length() > 0 && info[0].IsObject()) {
    Napi::Object obj = info[0].As<Napi::Object>();

    if (!ReadSaveOptions(obj, options)) {
      return env.Null();
    }

    Napi::Value encodingOpt = obj.Get("encoding");
    if (encodingOpt.IsString()) {
      encodingStr = encodingOpt.As<Napi::String>().Utf8Value();
      encoding = encodingStr.c_str();
    }
    if (env.IsExceptionPending()) {
      return env.Null();
    }
  } else if (info.Length() == 0 || info[0].IsUndefined() ||
             info[0].ToBoolean().Value()) {
    options |= XML_SAVE_FORMAT;
  }

  xmlCharEncodingHandler *handler = xmlFindCharEncodingHandler(encoding);
  if (handler == NULL) {
    Napi::Error::New(env,
                     "Unsupported encoding: \"" + std::string(encoding) + "\"")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  xmlBuffer *buf = xmlBufferCreate();
  xmlSaveCtxt *savectx = xmlSaveToBuffer(buf, encoding, options);
  xmlSaveTree(savectx, (xmlNode *)xml_obj);
  xmlSaveFlush(savectx);
  xmlSaveClose(savectx);

  // The saved bytes are in the requested encoding, but the string is made from
  // UTF-8. The "HTML" handler writes ASCII and has no input function. More than
  // 1 GiB is too long for a string in any encoding, so New() below throws.
  if (handler->input != NULL && strcmp(handler->name, "UTF-8") != 0 &&
      xmlBufferLength(buf) < (1 << 30)) {
    xmlBuffer *decoded = xmlBufferCreate();
    while (xmlBufferLength(buf) > 0 &&
           xmlCharEncInFunc(handler, decoded, buf) > 0) {
    }
    xmlBufferFree(buf);
    buf = decoded;
  }

  const char *text = (const char *)xmlBufferContent(buf);
  size_t length = xmlBufferLength(buf);
  // "UTF-16" starts with a byte order mark
  if (length >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0) {
    text += 3;
    length -= 3;
  }
  Napi::Value ret = env.Null();
  if (length > 0)
    ret = Napi::String::New(env, text, length);
  xmlBufferFree(buf);

  return ret;
}

Napi::Value XmlDocument::type(const Napi::CallbackInfo& info) {
  return Napi::String::New(info.Env(), "document");
}

// not called from node
// private api: wraps an existing xmlDoc* in a JS object
Napi::Object XmlDocument::New(Napi::Env env, xmlDoc *doc) {
  if (doc->_private) {
    return static_cast<XmlDocument *>(doc->_private)->Value();
  }

  XmlDocument *document;
  Napi::Object obj = Construct(env, document);
  if (document == nullptr) {
    xmlFreeDoc(doc);
    return obj;
  }

  // replace the document we created in the constructor
  document->xml_obj->_private = NULL;
  xmlFreeDoc(document->xml_obj);
  document->xml_obj = doc;

  // store ourselves in the document
  // this is how we can get instances of already existing v8 objects
  doc->_private = document;

  return obj;
}

int getParserOption(Napi::Object props, const char *key, int value,
                    bool defaultValue = true) {
  Napi::Value prop = props.Get(key);
  return !prop.IsUndefined() && prop.ToBoolean().Value() == defaultValue
             ? value
             : 0;
}

// Raw bytes of a Buffer, other typed array, or DataView. Returns false for
// any other value. (napi_is_buffer also accepts DataViews, which cannot be
// read as a Buffer, so this checks the concrete view type instead.)
static bool GetSourceBytes(Napi::Value value, const char *&data,
                           size_t &length) {
  if (value.IsTypedArray()) {
    Napi::TypedArray view = value.As<Napi::TypedArray>();
    data = static_cast<const char *>(view.ArrayBuffer().Data()) +
           view.ByteOffset();
    length = view.ByteLength();
    return true;
  }
  if (value.IsDataView()) {
    Napi::DataView view = value.As<Napi::DataView>();
    data = static_cast<const char *>(view.Data());
    length = view.ByteLength();
    return true;
  }
  return false;
}

// `html` selects which meaning to give the options whose libxml2 flag bits
// are shared between the XML and HTML parsers.
xmlParserOption getParserOptions(Napi::Object props, bool html) {
  int ret = 0;

  // http://xmlsoft.org/html/libxml-parser.html#xmlParserOption
  // http://www.xmlsoft.org/html/libxml-HTMLparser.html#htmlParserOption

  ret |= getParserOption(props, "recover",
                         XML_PARSE_RECOVER); // 1: recover on errors
  /*ret |= getParserOption(props, "recover", HTML_PARSE_RECOVER);           //
   * 1: Relaxed parsing*/

  ret |= getParserOption(props, "noent",
                         XML_PARSE_NOENT); // 2: substitute entities

  ret |= getParserOption(props, "dtdload",
                         XML_PARSE_DTDLOAD); // 4: load the external subset
  // HTML only: in the XML parser this bit means XML_PARSE_DTDLOAD, so
  // `doctype: false` would silently load the external DTD.
  if (html) {
    ret |= getParserOption(props, "doctype", HTML_PARSE_NODEFDTD,
                           false); // 4: do not default a doctype if not found
  }

  ret |= getParserOption(props, "dtdattr",
                         XML_PARSE_DTDATTR); // 8: default DTD attributes
  ret |= getParserOption(props, "dtdvalid",
                         XML_PARSE_DTDVALID); // 16: validate with the DTD

  ret |= getParserOption(props, "noerror",
                         XML_PARSE_NOERROR); // 32: suppress error reports
  ret |= getParserOption(props, "errors", HTML_PARSE_NOERROR,
                         false); // 32: suppress error reports

  ret |= getParserOption(props, "nowarning",
                         XML_PARSE_NOWARNING); // 64: suppress warning reports
  ret |= getParserOption(props, "warnings", HTML_PARSE_NOWARNING,
                         false); // 64: suppress warning reports

  ret |= getParserOption(props, "pedantic",
                         XML_PARSE_PEDANTIC); // 128: pedantic error reporting
  /*ret |= getParserOption(props, "pedantic", HTML_PARSE_PEDANTIC);         //
   * 128: pedantic error reporting*/

  ret |= getParserOption(props, "noblanks",
                         XML_PARSE_NOBLANKS); // 256: remove blank nodes
  ret |= getParserOption(props, "blanks", HTML_PARSE_NOBLANKS,
                         false); // 256: remove blank nodes

  ret |= getParserOption(
      props, "sax1", XML_PARSE_SAX1); // 512: use the SAX1 interface internally
  ret |= getParserOption(
      props, "xinclude",
      XML_PARSE_XINCLUDE); // 1024: Implement XInclude substitition

  ret |= getParserOption(props, "nonet",
                         XML_PARSE_NONET); // 2048: Forbid network access
  ret |= getParserOption(props, "net", HTML_PARSE_NONET,
                         false); // 2048: Forbid network access

  ret |= getParserOption(
      props, "nodict",
      XML_PARSE_NODICT); // 4096: Do not reuse the context dictionnary
  ret |= getParserOption(props, "dict", XML_PARSE_NODICT,
                         false); // 4096: Do not reuse the context dictionnary

  ret |= getParserOption(
      props, "nsclean",
      XML_PARSE_NSCLEAN); // 8192: remove redundant namespaces declarations
  // HTML only: in the XML parser this bit means XML_PARSE_NSCLEAN.
  if (html) {
    ret |= getParserOption(props, "implied", HTML_PARSE_NOIMPLIED,
                           false); // 8192: Do not add implied html/body elements
  }

  ret |= getParserOption(props, "nocdata",
                         XML_PARSE_NOCDATA); // 16384: merge CDATA as text nodes
  ret |= getParserOption(props, "cdata", XML_PARSE_NOCDATA,
                         false); // 16384: merge CDATA as text nodes

  ret |= getParserOption(
      props, "noxincnode",
      XML_PARSE_NOXINCNODE); // 32768: do not generate XINCLUDE START/END nodes
  ret |=
      getParserOption(props, "xincnode", XML_PARSE_NOXINCNODE,
                      false); // 32768: do not generate XINCLUDE START/END nodes

  ret |= getParserOption(
      props, "compact",
      XML_PARSE_COMPACT); // 65536: compact small text nodes; no modification of
                          // the tree allowed afterwards (will possibly crash if
                          // you try to modify the tree)
  /*ret |= getParserOption(props, "compact", HTML_PARSE_COMPACT , false);   //
   * 65536: compact small text nodes*/

  ret |= getParserOption(
      props, "old10",
      XML_PARSE_OLD10); // 131072: parse using XML-1.0 before update 5
  ret |= getParserOption(props, "old",
                         XML_PARSE_OLD10); // documented alias of old10

  ret |= getParserOption(
      props, "nobasefix",
      XML_PARSE_NOBASEFIX); // 262144: do not fixup XINCLUDE xml:base uris
  ret |= getParserOption(props, "basefix", XML_PARSE_NOBASEFIX,
                         false); // 262144: do not fixup XINCLUDE xml:base uris

  ret |= getParserOption(
      props, "huge",
      XML_PARSE_HUGE); // 524288: relax any hardcoded limit from the parser
  ret |= getParserOption(
      props, "oldsax",
      XML_PARSE_OLDSAX); // 1048576: parse using SAX2 interface before 2.7.0

  ret |= getParserOption(
      props, "ignore_enc",
      XML_PARSE_IGNORE_ENC); // 2097152: ignore internal document encoding hint
  /*ret |= getParserOption(props, "ignore_enc", HTML_PARSE_IGNORE_ENC);      //
   * 2097152: ignore internal document encoding hint*/

  ret |= getParserOption(props, "big_lines",
                         XML_PARSE_BIG_LINES); // 4194304: Store big lines
                                               // numbers in text PSVI field

  return (xmlParserOption)ret;
}

// Everything FromHtml() and FromXml() take from their JS arguments.
struct ParseInput {
  // Set for a string source; `data` points into it.
  std::string text;
  const char *data = nullptr;
  int length = 0;

  std::string base_url_str, encoding_str;
  // NULL if not given. Without an encoding libxml2 detects it.
  const char *base_url = NULL;
  const char *encoding = NULL;

  int options = 0;
  uint32_t max_errors = 0;
};

// Returns false with a JS exception pending if the arguments are not usable.
// Reading options can run JS (getters), which may parse something else, so
// this must finish before libxml2's process-wide error handler is set.
static bool ReadParseInput(const Napi::CallbackInfo &info, bool html,
                           ParseInput &out) {
  Napi::Env env = info.Env();

  // Non-object options (including primitives) have always been ignored.
  Napi::Object options = info[1].IsObject() ? info[1].As<Napi::Object>()
                                            : Napi::Object::New(env);
  if (!info[0].IsString() && !info[0].IsTypedArray() &&
      !info[0].IsDataView()) {
    Napi::TypeError::New(env, "source must be a string or Buffer")
        .ThrowAsJavaScriptException();
    return false;
  }

  if (!GetMaxErrors(env, options, out.max_errors)) {
    return false;
  }
  Napi::Value base_url = options.Get("baseUrl");
  if (base_url.IsString()) {
    out.base_url_str = base_url.As<Napi::String>().Utf8Value();
    out.base_url = out.base_url_str.c_str();
  }
  Napi::Value encoding = options.Get("encoding");
  if (encoding.IsString()) {
    out.encoding_str = encoding.As<Napi::String>().Utf8Value();
    out.encoding = out.encoding_str.c_str();
  }
  out.options = getParserOptions(options, html);
  if (html && getParserOption(options, "excludeImpliedElements", 1)) {
    out.options |= HTML_PARSE_NOIMPLIED | HTML_PARSE_NODEFDTD;
  }
  if (env.IsExceptionPending()) {
    return false;
  }

  // Last, because a getter could have detached or resized the buffer.
  size_t length = 0;
  if (info[0].IsString()) {
    out.text = info[0].As<Napi::String>().Utf8Value();
    out.data = out.text.c_str();
    length = out.text.length();
  } else {
    GetSourceBytes(info[0], out.data, length);
  }
  if (length > INT_MAX) {
    Napi::RangeError::New(env, "source must be smaller than 2 GiB")
        .ThrowAsJavaScriptException();
    return false;
  }
  out.length = static_cast<int>(length);
  return true;
}

// Throw libxml2's last error, or `fallback` if it did not report one.
static Napi::Value ThrowLastError(Napi::Env env, const char *fallback) {
  if (xmlError *error = xmlGetLastError()) {
    napi_throw(env, XmlSyntaxError::BuildSyntaxError(env, error));
  } else {
    Napi::Error::New(env, fallback).ThrowAsJavaScriptException();
  }
  return env.Null();
}

Napi::Value XmlDocument::FromHtml(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  ParseInput input;
  if (!ReadParseInput(info, true, input)) {
    return env.Null();
  }

  Napi::Array errors = Napi::Array::New(env);
  XmlSyntaxErrorContext errCtx = { env, &errors, input.max_errors, 0 };

  xmlResetLastError();
  xmlSetStructuredErrorFunc(reinterpret_cast<void *>(&errCtx),
                            XmlSyntaxError::PushToArray);
  htmlDocPtr doc = htmlReadMemory(input.data, input.length, input.base_url,
                                  input.encoding, input.options);
  xmlSetStructuredErrorFunc(NULL, NULL);

  if (!doc) {
    return ThrowLastError(env, "Could not parse XML string");
  }

  Napi::Object doc_handle = XmlDocument::New(env, doc);
  if (!doc_handle.IsEmpty()) {
    doc_handle.Set("errors", errors);
  }
  return doc_handle;
}

Napi::Value XmlDocument::FromXml(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  ParseInput input;
  if (!ReadParseInput(info, false, input)) {
    return env.Null();
  }

  Napi::Array errors = Napi::Array::New(env);
  XmlSyntaxErrorContext errCtx = { env, &errors, input.max_errors, 0 };

  xmlResetLastError();
  xmlSetStructuredErrorFunc(reinterpret_cast<void *>(&errCtx),
                            XmlSyntaxError::PushToArray);
  // A JS string was converted to UTF-8, whatever its XML declaration says.
  xmlDocPtr doc = xmlReadMemory(input.data, input.length, input.base_url,
                                info[0].IsString() ? "UTF-8" : input.encoding,
                                input.options);
  const bool included = (doc == NULL) ||
                        !(input.options & XML_PARSE_XINCLUDE) ||
                        (xmlXIncludeProcessFlags(doc, input.options) >= 0);
  xmlSetStructuredErrorFunc(NULL, NULL);

  if (!doc) {
    return ThrowLastError(env, "Could not parse XML string");
  }
  if (!included) {
    xmlFreeDoc(doc);
    return ThrowLastError(env, "Could not perform XInclude substitution");
  }

  Napi::Object doc_handle = XmlDocument::New(env, doc);
  if (doc_handle.IsEmpty()) {
    return doc_handle;
  }
  doc_handle.Set("errors", errors);

  if (xmlDocGetRootElement(doc) == NULL) {
    Napi::Error::New(env, "parsed document has no root element")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  return doc_handle;
}

Napi::Value XmlDocument::Validate(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() == 0 || info[0].IsNull() || info[0].IsUndefined()) {
    Napi::Error::New(env, "Must pass xsd").ThrowAsJavaScriptException();
    return env.Null();
  }
  XmlDocument *documentSchema = UnwrapArg<XmlDocument>(info[0]);
  if (documentSchema == nullptr) {
    Napi::Error::New(env, "Must pass XmlDocument").ThrowAsJavaScriptException();
    return env.Null();
  }

  uint32_t max_errors;
  if (!GetMaxErrors(env, info[1], max_errors)) {
    return env.Null();
  }

  Napi::Array errors = Napi::Array::New(env);
  XmlSyntaxErrorContext errCtx = { env, &errors, max_errors, 0 };

  xmlResetLastError();
  xmlSetStructuredErrorFunc(reinterpret_cast<void *>(&errCtx),
                            XmlSyntaxError::PushToArray);

  // libxml2 removes comments and blank text from the schema it is given.
  xmlDocPtr schema_doc = xmlCopyDoc(documentSchema->xml_obj, 1);

  // Every exit must restore the global error handler (it points at the
  // stack-local errCtx) and free whatever was created.
  xmlSchemaParserCtxtPtr parser_ctxt = NULL;
  xmlSchemaPtr schema = NULL;
  xmlSchemaValidCtxtPtr valid_ctxt = NULL;
  const char *failure = NULL;
  bool valid = false;

  parser_ctxt = xmlSchemaNewDocParserCtxt(schema_doc);
  if (parser_ctxt == NULL) {
    failure = "Could not create context for schema parser";
  } else if ((schema = xmlSchemaParse(parser_ctxt)) == NULL) {
    failure = "Invalid XSD schema";
  } else if ((valid_ctxt = xmlSchemaNewValidCtxt(schema)) == NULL) {
    failure = "Unable to create a validation context for the schema";
  } else {
    valid = xmlSchemaValidateDoc(valid_ctxt, xml_obj) == 0;
  }

  xmlSetStructuredErrorFunc(NULL, NULL);

  if (valid_ctxt != NULL) xmlSchemaFreeValidCtxt(valid_ctxt);
  if (schema != NULL) xmlSchemaFree(schema);
  if (parser_ctxt != NULL) xmlSchemaFreeParserCtxt(parser_ctxt);
  if (schema_doc != NULL) xmlFreeDoc(schema_doc);

  if (failure != NULL) {
    Napi::Error::New(env, failure).ThrowAsJavaScriptException();
    return env.Null();
  }

  Value().Set("validationErrors", errors);
  return Napi::Boolean::New(env, valid);
}

Napi::Value XmlDocument::RngValidate(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() == 0 || info[0].IsNull() || info[0].IsUndefined()) {
    Napi::Error::New(env, "Must pass xsd").ThrowAsJavaScriptException();
    return env.Null();
  }
  XmlDocument *documentSchema = UnwrapArg<XmlDocument>(info[0]);
  if (documentSchema == nullptr) {
    Napi::Error::New(env, "Must pass XmlDocument").ThrowAsJavaScriptException();
    return env.Null();
  }

  uint32_t max_errors;
  if (!GetMaxErrors(env, info[1], max_errors)) {
    return env.Null();
  }

  Napi::Array errors = Napi::Array::New(env);
  XmlSyntaxErrorContext errCtx = { env, &errors, max_errors, 0 };

  xmlResetLastError();
  xmlSetStructuredErrorFunc(reinterpret_cast<void *>(&errCtx),
                            XmlSyntaxError::PushToArray);

  // Every exit must restore the global error handler (it points at the
  // stack-local errCtx) and free whatever was created.
  xmlRelaxNGParserCtxtPtr parser_ctxt = NULL;
  xmlRelaxNGPtr schema = NULL;
  xmlRelaxNGValidCtxtPtr valid_ctxt = NULL;
  const char *failure = NULL;
  bool valid = false;

  parser_ctxt = xmlRelaxNGNewDocParserCtxt(documentSchema->xml_obj);
  if (parser_ctxt == NULL) {
    failure = "Could not create context for RELAX NG schema parser";
  } else if ((schema = xmlRelaxNGParse(parser_ctxt)) == NULL) {
    failure = "Invalid RELAX NG schema";
  } else if ((valid_ctxt = xmlRelaxNGNewValidCtxt(schema)) == NULL) {
    failure = "Unable to create a validation context for the RELAX NG schema";
  } else {
    valid = xmlRelaxNGValidateDoc(valid_ctxt, xml_obj) == 0;
  }

  xmlSetStructuredErrorFunc(NULL, NULL);

  if (valid_ctxt != NULL) xmlRelaxNGFreeValidCtxt(valid_ctxt);
  if (schema != NULL) xmlRelaxNGFree(schema);
  if (parser_ctxt != NULL) xmlRelaxNGFreeParserCtxt(parser_ctxt);

  if (failure != NULL) {
    Napi::Error::New(env, failure).ThrowAsJavaScriptException();
    return env.Null();
  }

  Value().Set("validationErrors", errors);
  return Napi::Boolean::New(env, valid);
}

Napi::Value XmlDocument::SchematronValidate(const Napi::CallbackInfo& info) {
  Napi::Env env = info.Env();

  if (info.Length() == 0 || info[0].IsNull() || info[0].IsUndefined()) {
    Napi::Error::New(env, "Must pass schema").ThrowAsJavaScriptException();
    return env.Null();
  }
  XmlDocument *documentSchema = UnwrapArg<XmlDocument>(info[0]);
  if (documentSchema == nullptr) {
    Napi::Error::New(env, "Must pass XmlDocument").ThrowAsJavaScriptException();
    return env.Null();
  }

  uint32_t max_errors;
  if (!GetMaxErrors(env, info[1], max_errors)) {
    return env.Null();
  }

  Napi::Array errors = Napi::Array::New(env);
  XmlSyntaxErrorContext errCtx = { env, &errors, max_errors, 0 };

  xmlSchematronParserCtxtPtr parser_ctxt =
      xmlSchematronNewDocParserCtxt(documentSchema->xml_obj);
  if (parser_ctxt == NULL) {
    Napi::Error::New(env,
                     "Could not create context for Schematron schema parser")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  xmlSchematronPtr schema = xmlSchematronParse(parser_ctxt);
  if (schema == NULL) {
    xmlSchematronFreeParserCtxt(parser_ctxt);
    Napi::Error::New(env, "Invalid Schematron schema")
        .ThrowAsJavaScriptException();
    return env.Null();
  }

  xmlSchematronValidCtxtPtr valid_ctxt =
      xmlSchematronNewValidCtxt(schema, XML_SCHEMATRON_OUT_ERROR);
  if (valid_ctxt == NULL) {
    xmlSchematronFree(schema);
    xmlSchematronFreeParserCtxt(parser_ctxt);
    Napi::Error::New(env,
                     "Unable to create a validation context for the Schematron schema")
        .ThrowAsJavaScriptException();
    return env.Null();
  }
  xmlSchematronSetValidStructuredErrors(valid_ctxt, XmlSyntaxError::PushToArray,
                                        reinterpret_cast<void *>(&errCtx));

  bool valid = xmlSchematronValidateDoc(valid_ctxt, xml_obj) == 0;

  xmlSchematronSetValidStructuredErrors(valid_ctxt, NULL, NULL);
  Value().Set("validationErrors", errors);

  xmlSchematronFreeValidCtxt(valid_ctxt);
  xmlSchematronFree(schema);
  xmlSchematronFreeParserCtxt(parser_ctxt);

  return Napi::Boolean::New(env, valid);
}

XmlDocument::XmlDocument(const Napi::CallbackInfo& info)
    : Napi::ObjectWrap<XmlDocument>(info) {
  NAPI_CONSTRUCTOR_CHECK(XmlDocument)

  ReleaseCollectedMemory(info.Env());
  LiveObjects<XmlDocument>()[this] = this;

  std::string versionStr =
      (info.Length() > 0 && info[0].IsString())
          ? info[0].As<Napi::String>().Utf8Value()
          : "1.0";
  xmlDoc *doc = xmlNewDoc((const xmlChar *)versionStr.c_str());

  std::string encodingStr =
      (info.Length() > 1 && info[1].IsString())
          ? info[1].As<Napi::String>().Utf8Value()
          : "utf8";

  xml_obj = doc;
  xml_obj->_private = this;
  setEncoding(encodingStr.c_str());
}

XmlDocument::~XmlDocument() {
  LiveObjects<XmlDocument>().erase(this);
  release();
}

void XmlDocument::release() {
  if (xml_obj == nullptr) {
    return; // the constructor threw, or this is the second time
  }
  xml_obj->_private = NULL;
  for (xmlDtd *dtd : retired_dtds) {
    xmlFreeDtd(dtd);
  }
  xmlFreeDoc(xml_obj);
  xml_obj = nullptr;
}

void XmlDocument::Init(Napi::Env env, Napi::Object exports) {
  Napi::Function func = DefineClass(env, "Document", {
    InstanceMethod("root", &XmlDocument::Root),
    InstanceMethod("version", &XmlDocument::Version),
    InstanceMethod("encoding", &XmlDocument::Encoding),
    InstanceMethod("toString", &XmlDocument::ToString),
    InstanceMethod("validate", &XmlDocument::Validate),
    InstanceMethod("rngValidate", &XmlDocument::RngValidate),
    InstanceMethod("schematronValidate", &XmlDocument::SchematronValidate),
    InstanceMethod("_setDtd", &XmlDocument::SetDtd),
    InstanceMethod("getDtd", &XmlDocument::GetDtd),
    InstanceMethod("type", &XmlDocument::type),
  });

  constructor(env) = Napi::Persistent(func);

  exports.Set("Document", func);

  // Static methods on exports (not on prototype)
  exports.Set("fromXml", Napi::Function::New(env, XmlDocument::FromXml));
  exports.Set("fromHtml", Napi::Function::New(env, XmlDocument::FromHtml));

  XmlNamespace::Init(env, exports);
  XmlAttribute::Init(env, exports);
  XmlElement::Init(env, exports);
  XmlText::Init(env, exports);
  XmlComment::Init(env, exports);
  XmlProcessingInstruction::Init(env, exports);
}

} // namespace libxmljs
