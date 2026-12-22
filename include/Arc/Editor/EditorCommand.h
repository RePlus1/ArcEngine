#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Editor
{
class EditorServices;

class IEditorCommand
{
public:
    virtual ~IEditorCommand() = default;
    [[nodiscard]] virtual std::string_view label() const noexcept = 0;
    [[nodiscard]] virtual bool execute(EditorServices& services) = 0;
    [[nodiscard]] virtual bool undo(EditorServices& services) = 0;
};

class CommandHistory final
{
public:
    explicit CommandHistory(std::size_t maximumEntries = 256);

    [[nodiscard]] bool execute(
        EditorServices& services,
        std::unique_ptr<IEditorCommand> command);
    [[nodiscard]] bool undo(EditorServices& services);
    [[nodiscard]] bool redo(EditorServices& services);

    [[nodiscard]] bool beginTransaction(std::string label);
    [[nodiscard]] bool commitTransaction();
    [[nodiscard]] bool cancelTransaction(EditorServices& services);

    void clear();

    [[nodiscard]] bool canUndo() const noexcept { return !undoStack_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redoStack_.empty(); }
    [[nodiscard]] bool hasActiveTransaction() const noexcept { return transaction_.has_value(); }
    [[nodiscard]] std::size_t undoCount() const noexcept { return undoStack_.size(); }
    [[nodiscard]] std::size_t redoCount() const noexcept { return redoStack_.size(); }
    [[nodiscard]] std::optional<std::string_view> undoLabel() const noexcept;
    [[nodiscard]] std::optional<std::string_view> redoLabel() const noexcept;

private:
    struct Transaction final
    {
        std::string label;
        std::vector<std::unique_ptr<IEditorCommand>> commands;
    };

    void pushUndo(std::unique_ptr<IEditorCommand> command);

    std::size_t maximumEntries_;
    std::vector<std::unique_ptr<IEditorCommand>> undoStack_;
    std::vector<std::unique_ptr<IEditorCommand>> redoStack_;
    std::optional<Transaction> transaction_;
};
}
