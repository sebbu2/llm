add_executable(FormatInfoApp WIN32
    Program.cs
    MainForm.cs
)

set_target_properties(FormatInfoApp PROPERTIES
    DOTNET_TARGET_FRAMEWORK "net8.0-windows"
    VS_GLOBAL_UseWindowsForms "true"
)
