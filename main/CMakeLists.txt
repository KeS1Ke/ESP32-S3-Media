idf_component_register(SRCS "main.c"
                       REQUIRES weather ai_control remote_control resource_guard voice_control plan_monitor board ui media camera wifi settings_store)
