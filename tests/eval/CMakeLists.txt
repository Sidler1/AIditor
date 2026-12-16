# The offline eval of the AI actions, see docs/features/ai-eval.md.
aiditor_test(tst_aieval)
target_sources(tst_aieval PRIVATE EvalCase.cpp EvalCase.h EvalRun.cpp EvalRun.h)
target_compile_definitions(tst_aieval PRIVATE EVAL_CASES="${CMAKE_CURRENT_SOURCE_DIR}/cases")
