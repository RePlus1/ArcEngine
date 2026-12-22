#pragma once
namespace Arc::Editor
{
struct DocumentDraft
{
    virtual ~DocumentDraft() = default;
    virtual bool modified() const = 0;
    virtual bool saveDraft() = 0;
};
} // namespace Arc::Editor
