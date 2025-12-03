Import("env")
from os.path import join, isfile

# Load .env file and append to build flags
env_file = join(env.get("PROJECT_DIR"), ".env")

if isfile(env_file):
    try:
        with open(env_file, "r", encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if line and not line.startswith("#") and "=" in line:
                    key, value = line.split("=", 1)
                    key = key.strip()
                    value = value.strip()
                    
                    # Append as build flag: -D KEY="value"
                    env.Append(CPPDEFINES=[(key, f'\\"{value}\\"')])
                    print(f"Loaded {key}={value} from .env")
                    
    except Exception as e:
        print(f"Error loading .env: {e}")
        import traceback
        traceback.print_exc()
