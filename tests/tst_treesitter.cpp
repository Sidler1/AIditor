// Smoke test: tree-sitter links, accepts our grammars and parses a snippet. A
// comment sign inside a string must not start a comment.
#include <QtTest>

#include <tree_sitter/api.h>

#include <memory>

extern "C" {
const TSLanguage *tree_sitter_cpp();
const TSLanguage *tree_sitter_python();
}
Q_DECLARE_OPAQUE_POINTER(const TSLanguage *)

class TstTreeSitter : public QObject {
    Q_OBJECT

private slots:
    void parsesSnippet_data();
    void parsesSnippet();
};

void TstTreeSitter::parsesSnippet_data()
{
    QTest::addColumn<const TSLanguage *>("language");
    QTest::addColumn<QByteArray>("source");
    QTest::addColumn<QStringList>("topLevel");
#ifdef AIDITOR_TREE_SITTER_CPP
    QTest::newRow("cpp") << tree_sitter_cpp()
                         << QByteArray("int main() { return f(R\"(// no)\"); } // yes\n")
                         << QStringList{"function_definition", "comment"};
#endif
#ifdef AIDITOR_TREE_SITTER_PYTHON
    QTest::newRow("python") << tree_sitter_python() << QByteArray("s = '# no'  # yes\n")
                            << QStringList{"expression_statement", "comment"};
#endif
}

void TstTreeSitter::parsesSnippet()
{
    QFETCH(const TSLanguage *, language);
    QFETCH(QByteArray, source);

    const std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser(ts_parser_new(),
                                                                        ts_parser_delete);
    // Fails when the library is too old or too new for the grammar.
    QVERIFY(ts_parser_set_language(parser.get(), language));
    const std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree(
        ts_parser_parse_string(parser.get(), nullptr, source.constData(), uint32_t(source.size())),
        ts_tree_delete);
    QVERIFY(tree);

    const TSNode root = ts_tree_root_node(tree.get());
    QVERIFY(!ts_node_has_error(root));
    QStringList topLevel;
    for (uint32_t i = 0; i < ts_node_named_child_count(root); ++i)
        topLevel += QString::fromUtf8(ts_node_type(ts_node_named_child(root, i)));
    QTEST(topLevel, "topLevel");
}

QTEST_MAIN(TstTreeSitter)
#include "tst_treesitter.moc"
