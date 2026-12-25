// Copyright 2009, Squish Tech, LLC.
#ifndef SRC_LIBXMLJS_H_
#define SRC_LIBXMLJS_H_

#include <unordered_map>

#include <napi.h>

#define LIBXMLJS_ARGUMENT_TYPE_CHECK(arg, type, err)                           \
  if (!arg.type()) {                                                           \
    Napi::TypeError::New(info.Env(), err).ThrowAsJavaScriptException();        \
    return info.Env().Undefined();                                             \
  }

#define NAPI_CONSTRUCTOR_CHECK(name)                                           \
  if (info.NewTarget().IsEmpty()) {                                            \
    Napi::TypeError::New(info.Env(),                                           \
                         "Class constructor " #name                            \
                         " cannot be invoked without 'new'")                  \
        .ThrowAsJavaScriptException();                                         \
    return;                                                                    \
  }

namespace libxmljs {

// JS constructors for each wrapper class. Node-API gives every env (the main
// thread and each worker thread) its own copy; process-wide statics would be
// overwritten by each worker and left dangling when it exits.
struct InstanceData {
  Napi::FunctionReference document;
  Napi::FunctionReference element;
  Napi::FunctionReference attribute;
  Napi::FunctionReference text;
  Napi::FunctionReference comment;
  Napi::FunctionReference pi;
  Napi::FunctionReference ns;
  Napi::FunctionReference sax_parser;
  Napi::FunctionReference sax_push_parser;
  Napi::FunctionReference text_writer;
};

inline InstanceData *GetInstanceData(Napi::Env env) {
  return env.GetInstanceData<InstanceData>();
}

// This thread's live native objects of class T, by the pointer that
// napi_unwrap() returns for their JS object.
template <typename T> std::unordered_map<void *, T *> &LiveObjects() {
  static thread_local std::unordered_map<void *, T *> objects;
  return objects;
}

// The T behind a JS argument, or nullptr if it is not one. `instanceof` does
// not prove that (Object.create(Document.prototype) passes it), and the
// pointer may belong to another class or addon, so look it up before use.
template <typename T> T *UnwrapArg(Napi::Value value) {
  void *data = nullptr;
  if (!value.IsObject() ||
      (napi_unwrap(value.Env(), value, &data) != napi_ok)) {
    return nullptr;
  }
  auto found = LiveObjects<T>().find(data);
  return (found == LiveObjects<T>().end()) ? nullptr : found->second;
}

// Create a T with no arguments, and get its native object. While a worker is
// being terminated either step can fail; then the result is empty and
// `wrapper` is nullptr.
template <typename T> Napi::Object Construct(Napi::Env env, T *&wrapper) {
  Napi::Object obj = T::constructor(env).New({});
  wrapper = obj.IsEmpty() ? nullptr : T::Unwrap(obj);
  return (wrapper == nullptr) ? Napi::Object() : obj;
}

// Node runs finalizers only between event-loop turns, so a loop that never
// pauses would keep every document. Do their work here for the objects that
// are already collected. Only call this where no raw node pointer is in use
// that a live JS object does not keep alive.
void ReleaseCollectedMemory(Napi::Env env);

#ifdef LIBXML_DEBUG_ENABLED
static const bool debugging = true;
#else
static const bool debugging = false;
#endif

// Ensure that libxml is properly initialised and destructed at shutdown
class LibXMLJS {
public:
  LibXMLJS();
  virtual ~LibXMLJS();

private:
  static LibXMLJS instance;
};

} // namespace libxmljs

#endif // SRC_LIBXMLJS_H_
