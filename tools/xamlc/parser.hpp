#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "markup.hpp"
#include "natui/core/binding.hpp"
#include "natui/core/prop_value.hpp"
#include "natui/core/schema.hpp"

namespace natui::xamlc
{
    inline constexpr std::size_t k_max_xml_depth = 128;

    struct compiled_prop_assign
    {
        core::prop_id id{};
        std::variant<core::prop_value, std::shared_ptr<const markup_expr>> value;
        std::string named_font_size;
    };

    struct compiled_event_hook
    {
        core::event_id id{};
        std::string handler_name;
    };

    struct style_def
    {
        std::string key; // empty => implicit style for target_type
        std::string target_type;
        std::string based_on_key;
        std::vector<compiled_prop_assign> setters;
    };

    struct resource_value_def
    {
        std::string key;
        std::variant<core::prop_value, std::shared_ptr<const markup_expr>> value;
    };

    struct resource_dict_ast
    {
        std::vector<resource_value_def> values;
        std::vector<style_def> styles;
    };

    struct element_ast;
    struct collection_templates_ast;

    struct element_ast
    {
        core::control_kind kind{};
        std::string x_name;
        std::string x_data_type;
        resource_dict_ast resources;
        std::vector<compiled_prop_assign> props;
        std::vector<compiled_event_hook> events;
        std::vector<element_ast> children;
        std::shared_ptr<collection_templates_ast> collection_templates;
    };

    struct collection_templates_ast
    {
        std::optional<element_ast> item_template;
        std::optional<element_ast> group_header_template;
        std::optional<element_ast> group_footer_template;
        std::optional<element_ast> header_template;
        std::optional<element_ast> footer_template;
        std::optional<element_ast> empty_view_template;
        std::optional<element_ast> empty_view_element;
    };

    struct template_def
    {
        std::string key;
        bool is_control_template{false};
        element_ast root;
    };

    struct xaml_document
    {
        std::string cpp_namespace{"natui::generated"};
        std::string class_name;
        std::string root_data_type;
        std::vector<template_def> templates;
        element_ast root;
    };

    struct xaml_parse_result
    {
        std::optional<xaml_document> doc;
        std::string error;

        [[nodiscard]] bool ok() const noexcept
        {
            return error.empty() && doc.has_value();
        }
    };

    [[nodiscard]] bool is_valid_cpp_identifier(std::string_view s) noexcept;
    [[nodiscard]] bool is_valid_cpp_namespace(std::string_view ns);
    [[nodiscard]] bool is_valid_type_arguments(std::string_view args) noexcept;

    [[nodiscard]] xaml_parse_result parse_xaml_string(std::string_view xml_text,
                                                      std::string_view override_namespace = {},
                                                      std::string_view override_class = {});
    [[nodiscard]] xaml_parse_result parse_xaml_file(std::string_view path,
                                                    std::string_view override_namespace = {},
                                                    std::string_view override_class = {});
} // namespace natui::xamlc
