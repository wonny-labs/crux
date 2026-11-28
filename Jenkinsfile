// Crux CI on Jenkins: a thin wrapper around scripts/ci/run-tier.sh (docs/ci.md#jenkins).
//
// A Multibranch Pipeline builds branches and change requests. The tier comes from the build:
// a branch build runs fast, a change request full, the default branch full after a merge, and the
// nightly timer on the default branch runs nightly. The TIER parameter overrides it.
// The pipeline has nine stages in a fixed order. stageModes() below sets each one to blocking,
// warning or off (docs/ci.md#stage-switches). Every job stage builds the Dev Container image
// without the J-Link software (CRUX_JLINK=0) and runs one job of scripts/ci/checks.toml through
// scripts/ci/jenkins/run-job.sh. The web stages need an agent labelled crux-web with Node.js and
// Google Chrome.

// Stage switches: the one place that sets each stage (docs/ci.md#stage-switches).
//   blocking  a failure fails the stage and the build
//   warning   a failure marks the stage and the build UNSTABLE (yellow); the build goes on
//   off       the stage is skipped (grey), and the build is marked UNSTABLE if the stage has content
// A stage listed in stagesWithoutContent() has no steps yet: it must stay off.
def stageModes() {
    return [
        'Checkout'        : 'blocking',
        'Prepare CI Image': 'blocking',
        'Build and Test'  : 'blocking',
        'Code Analysis'   : 'warning',
        'Quality Gate'    : 'off',
        'Security Scan'   : 'off',
        'Package'         : 'off',
        'Sign'            : 'off',
        'Publish'         : 'off',
    ]
}

def stagesWithoutContent() {
    return ['Quality Gate', 'Security Scan', 'Package', 'Sign', 'Publish']
}

// The nine stages in their order. stageModes() must set each of them and nothing else.
def stageNames() {
    return ['Checkout', 'Prepare CI Image', 'Build and Test', 'Code Analysis', 'Quality Gate',
            'Security Scan', 'Package', 'Sign', 'Publish']
}

// Checks every switch. stageOn() calls it, so the when of Checkout, the first stage, fails the
// build on a wrong switch before any stage runs, whether Checkout itself is on or off.
def checkStageSwitches() {
    def modes = stageModes()
    for (String name in modes.keySet()) {
        if (!(name in stageNames())) {
            error("Stage switch '${name}' names no stage. Use the names of stageNames(). See docs/ci.md#stage-switches.")
        }
    }
    for (String name in stageNames()) {
        stageMode(name)
    }
}

// The stage's mode, after checking its switch.
def stageMode(String name) {
    String mode = stageModes()[name]
    if (!(mode in ['blocking', 'warning', 'off'])) {
        error("Stage switch for '${name}' is '${mode}'. Set it to blocking, warning or off in stageModes(). See docs/ci.md#stage-switches.")
    }
    if (mode != 'off' && name in stagesWithoutContent()) {
        error("Stage '${name}' has no content yet, so it cannot be ${mode}. Set it to off in stageModes(). See docs/ci.md#stage-switches.")
    }
    return mode
}

def stageOn(String name) {
    checkStageSwitches()
    return stageMode(name) != 'off'
}

// Runs body under the stage's switch. In warning mode a failure marks the stage and the build
// UNSTABLE instead of failing them; an abort or timeout still stops the build.
def gated(String name, Closure body) {
    if (stageMode(name) == 'warning') {
        catchError(buildResult: 'UNSTABLE', stageResult: 'UNSTABLE', catchInterruptions: false,
                   message: "Stage '${name}' failed in warning mode; the build goes on as UNSTABLE. See docs/ci.md#stage-switches.") {
            body()
        }
    } else {
        body()
    }
}

// A stage without content stops here, so it can never pass.
def noContent(String name) {
    error("Stage '${name}' has no content yet. See docs/ci.md#stage-switches.")
}

// Prints every stage's switch, and marks the build UNSTABLE for each stage with content that is
// off, so a build with a stage switched off is never green.
def reportStageSwitches() {
    def modes = stageModes()
    String text = 'Stage switches (docs/ci.md#stage-switches):'
    for (String name in modes.keySet()) {
        String note = name in stagesWithoutContent() ? ' (no content yet)' : ''
        text += "\n  ${name}: ${modes[name]}${note}"
    }
    echo(text)
    for (String name in modes.keySet()) {
        if (modes[name] == 'off' && !(name in stagesWithoutContent())) {
            unstable("Stage '${name}' is off, so its checks did not run. Set it to blocking or warning in stageModes(). See docs/ci.md#stage-switches.")
        }
    }
}

// Runs one repository script of scripts/ci/jenkins under the stage's switch, then removes the
// stage's workspace.
def runScript(String name, String script) {
    try {
        gated(name) {
            sh script
        }
    } finally {
        deleteDir()
    }
}

// Runs one job under the stage's switch, publishes its JUnit report and logs, then removes the
// stage's workspace, which also holds the west workspace of the build. A job whose tier selects no
// check marks its stage NOT_BUILT and skips the job's set-up.
def runJob(String job) {
    runJob(job, 'Build and Test', env.TIER)
}

def runJob(String job, String name, String tier) {
    try {
        gated(name) {
            withEnv(["TIER=${tier}"]) {
                String count = sh(returnStdout: true, script: "scripts/ci/run-tier.sh \"\$TIER\" --job ${job} --count").trim()
                if (count == '0') {
                    // Nothing selected: the stage shows as not built, never green; the build result stays as it is.
                    catchError(buildResult: 'SUCCESS', stageResult: 'NOT_BUILT') {
                        error("Job ${job} has no check selected in tier ${tier}, so its stage did not run. See docs/ci.md#stage-switches.")
                    }
                } else {
                    sh "scripts/ci/jenkins/run-job.sh ${job}"
                }
            }
        }
    } finally {
        junit allowEmptyResults: true, testResults: 'build/ci/*.junit.xml'
        archiveArtifacts allowEmptyArchive: true, artifacts: 'build/ci/**'
        dir('..') {
            deleteDir()
        }
    }
}

pipeline {
    agent none
    parameters {
        choice(name: 'TIER', choices: ['auto', 'fast', 'full', 'nightly'],
               description: 'CI tier (docs/ci.md). auto decides from the build.')
        string(name: 'BASE', defaultValue: '',
               description: 'Compare the change with this ref or commit (docs/ci.md). Empty: derived from the build.')
    }
    triggers {
        cron(env.BRANCH_NAME == 'main' ? 'H 2 * * *' : '')
    }
    options {
        disableConcurrentBuilds(abortPrevious: env.BRANCH_NAME != 'main')
        timeout(time: 3, unit: 'HOURS')
        buildDiscarder(logRotator(numToKeepStr: '30'))
    }
    environment {
        TIER = "${params.TIER ?: 'auto'}"
        CRUX_CI_BASE = "${params.BASE ?: ''}"
        CRUX_CI_TRIGGER = "${currentBuild.getBuildCauses('hudson.triggers.TimerTrigger$TimerTriggerCause') ? 'timer' : ''}"
        CRUX_CACHE_DIR = '/opt/crux-cache'
        ZEPHYR_SDK_INSTALL_DIR = '/opt/crux-cache/sdk/zephyr-sdk-1.0.1'
        CLANG_FORMAT = 'clang-format'
        CC = 'clang-18'
        CXX = 'clang++-18'
    }
    stages {
        stage('Checkout') {
            when { beforeAgent true; expression { stageOn('Checkout') } }
            agent any
            steps { script { runScript('Checkout', 'scripts/ci/jenkins/pre-check.sh') } }
        }
        stage('Prepare CI Image') {
            when { beforeAgent true; expression { stageOn('Prepare CI Image') } }
            agent any
            steps { script { runScript('Prepare CI Image', 'scripts/ci/jenkins/prepare-image.sh') } }
        }
        stage('Build and Test') {
            when { beforeAgent true; expression { stageOn('Build and Test') } }
            parallel {
                stage('host') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/host/crux" } }
                    steps { script { runJob('host') } }
                }
                stage('host-build-tests') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/host-build-tests/crux" } }
                    steps { script { runJob('host-build-tests') } }
                }
                stage('host-build-tests-large') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/host-build-tests-large/crux" } }
                    steps { script { runJob('host-build-tests-large') } }
                }
                stage('zephyr-emmc') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-emmc/crux" } }
                    steps { script { runJob('zephyr-emmc') } }
                }
                stage('zephyr-storage') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-storage/crux" } }
                    steps { script { runJob('zephyr-storage') } }
                }
                stage('zephyr-file') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-file/crux" } }
                    steps { script { runJob('zephyr-file') } }
                }
                stage('zephyr-controller') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-controller/crux" } }
                    steps { script { runJob('zephyr-controller') } }
                }
                stage('zephyr-integration') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-integration/crux" } }
                    steps { script { runJob('zephyr-integration') } }
                }
                stage('zephyr-runtime') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-runtime/crux" } }
                    steps { script { runJob('zephyr-runtime') } }
                }
                stage('zephyr-system') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-system/crux" } }
                    steps { script { runJob('zephyr-system') } }
                }
                stage('zephyr-io') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/zephyr-io/crux" } }
                    steps { script { runJob('zephyr-io') } }
                }
                stage('psa-crypto') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/psa-crypto/crux" } }
                    steps { script { runJob('psa-crypto') } }
                }
                stage('psa-management') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/psa-management/crux" } }
                    steps { script { runJob('psa-management') } }
                }
                stage('hab-signing') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/hab-signing/crux" } }
                    steps { script { runJob('hab-signing') } }
                }
                stage('docs') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/docs/crux" } }
                    steps { script { runJob('docs') } }
                }
                stage('coverage-native-sim') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/coverage-native-sim/crux" } }
                    steps { script { runJob('coverage-native-sim') } }
                }
                stage('web-specification') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-specification/crux" } }
                    steps { script { runJob('web-specification') } }
                }
                stage('web-client') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-client/crux" } }
                    steps { script { runJob('web-client') } }
                }
                stage('web-browser') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-browser/crux" } }
                    steps { script { runJob('web-browser') } }
                }
                stage('web-angular') {
                    agent { node { label 'crux-web'; customWorkspace "crux-ci/${env.BUILD_TAG}/web-angular/crux" } }
                    steps { script { runJob('web-angular') } }
                }
            }
        }
        stage('Code Analysis') {
            when { beforeAgent true; expression { stageOn('Code Analysis') } }
            parallel {
                // Host coverage on every build: the coverage-host job's checks are in the full tier, so
                // this stage runs the job with the nightly tier to cover fast branch builds too (docs/ci.md#stages).
                stage('coverage-host') {
                    agent { dockerfile { filename '.devcontainer/Dockerfile'; dir '.'; additionalBuildArgs '--build-arg CRUX_JLINK=0'; args '-v crux-ci-cache:/opt/crux-cache'; customWorkspace "crux-ci/${env.BUILD_TAG}/coverage-host/crux" } }
                    steps { script { runJob('coverage-host', 'Code Analysis', 'nightly') } }
                }
            }
        }
        stage('Quality Gate') {
            when { beforeAgent true; expression { stageOn('Quality Gate') } }
            steps { script { noContent('Quality Gate') } }
        }
        stage('Security Scan') {
            when { beforeAgent true; expression { stageOn('Security Scan') } }
            steps { script { noContent('Security Scan') } }
        }
        stage('Package') {
            when { beforeAgent true; expression { stageOn('Package') } }
            steps { script { noContent('Package') } }
        }
        stage('Sign') {
            when { beforeAgent true; expression { stageOn('Sign') } }
            steps { script { noContent('Sign') } }
        }
        stage('Publish') {
            when { beforeAgent true; expression { stageOn('Publish') } }
            steps { script { noContent('Publish') } }
        }
    }
    post {
        always {
            script { reportStageSwitches() }
        }
    }
}
