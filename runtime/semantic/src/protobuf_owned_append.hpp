#pragma once
#if defined(CANVAS_SEMANTIC_PROTOBUF)
#include <google/protobuf/arena.h>
#include <google/protobuf/repeated_ptr_field.h>
#include <memory>
namespace canvas::semantic::internal {
// Allocate from the parent's storage before registering the child. This keeps
// ownership local to one arena, or with the caller until a heap parent takes it.
template<class Parent, class Child>
Child* emplaceOwned(Parent& parent, void (Parent::*set)(Child*)) {
    if (auto* arena = parent.GetArena()) {
        auto* value = google::protobuf::Arena::Create<Child>(arena);
        (parent.*set)(value);
        return value;
    }
    auto value = std::make_unique<Child>();
    auto* result = value.get();
    (parent.*set)(result);
    value.release();
    return result;
}

// Construct the repeated element before changing the repeated field count.
template<class T> T* appendOwned(google::protobuf::RepeatedPtrField<T>* values) {
    if (auto* arena = values->GetArena()) {
        auto* value = google::protobuf::Arena::Create<T>(arena);
        values->AddAllocated(value);
        return value;
    }
    auto value=std::make_unique<T>();
    auto* result=value.get();
    values->AddAllocated(result);
    (void)value.release();
    return result;
}
}
#endif
